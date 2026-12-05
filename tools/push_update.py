"""Installs firmware on the monitor now, over the local network, instead of
waiting for its own schedule (README "Updates").

  python tools/push_update.py dev [FIRMWARE.bin]   push a build from this PC
  python tools/push_update.py release [vX.Y.Z]     wait for the GitHub release, then install it
  python tools/push_update.py --make-key           create include/ota_push_key.h (once)

`pio run -t ota` builds and then runs `dev` on the build.

--host picks the monitor (default: $SEN66_HOST, else sen66-air-monitor.local).

dev: the build goes straight to the monitor (TCP port 8080), signed with the
key in include/ota_push_key.h. The monitor learns that key from any build
made with it, so flash one over USB first. It goes through the same spare
slot, checksum and 5-minute check as a release, and the monitor goes back by
itself if the build does not work.

release: needs no key. It waits until GitHub has published the release (the
workflow takes about 4 minutes after the tag is pushed), then tells the
monitor to install it, as Install now on the web page does.

Both follow the monitor until the new version runs and has confirmed itself.
"""
import argparse
import hashlib
import hmac
import json
import os
import re
import secrets
import socket
import subprocess
import sys
import time
import urllib.error
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY_FILE = os.path.join(ROOT, "include", "ota_push_key.h")
DEFAULT_BIN = os.path.join(ROOT, ".pio", "build", "waveshare-s3-lcd2", "firmware.bin")
PUSH_PORT = 8080
RELEASE = re.compile(r"^v\d+\.\d+\.\d+$")


def fail(text):
    print(text, file=sys.stderr, flush=True)
    sys.exit(1)


def say(text):
    print(text, flush=True)


# --- the monitor's web API ---

def state(host, timeout=5):
    return json.loads(urllib.request.urlopen("http://%s/api/state" % host, timeout=timeout).read())


def post(host, path, body):
    req = urllib.request.Request("http://%s%s" % (host, path), json.dumps(body).encode(),
                                 {"Content-Type": "application/json"})
    try:
        return json.loads(urllib.request.urlopen(req, timeout=10).read())
    except urllib.error.HTTPError as e:
        return json.loads(e.read() or b"{}")


def reachable_state(host):
    try:
        return state(host, timeout=8)
    except Exception as e:
        fail("Cannot reach the monitor at %s (%s). Pass --host with its address." % (host, e))


def wait_until_settled(host):
    """A monitor still checking its last update takes no new one."""
    deadline = time.time() + 330
    said = False
    while True:
        u = reachable_state(host)["update"]
        if not u.get("verifying") and u.get("phase") == "idle":
            return u
        if time.time() > deadline:
            fail("The monitor is still busy with its last update; try again later.")
        if not said:
            say("Waiting for the monitor to finish checking its last update...")
            said = True
        time.sleep(3)


def follow(host, target, started, uptime):
    """Prints the install's progress until the monitor has restarted into
    `target` and it has confirmed itself. `uptime`: the monitor's before."""
    last = None
    phase = None
    down = False
    restarted = False
    deadline = time.time() + 600
    while time.time() < deadline:
        try:
            st = state(host, timeout=4)
        except Exception:
            # A download from GitHub stalls the web page for seconds at a
            # time; only an unreachable monitor outside one is a restart.
            if not down and phase not in ("checking", "downloading"):
                say("  restarting...")
                down = True
            time.sleep(2)
            continue
        down = False
        u = st["update"]
        phase = u["phase"]
        restarted = restarted or st["uptimeS"] < uptime
        uptime = st["uptimeS"]
        if restarted and u["version"] == target and not u["verifying"]:
            say("Done: %s is running and confirmed (\"%s\")." % (target, u["message"]))
            return
        fresh = u.get("messageAt", 0) >= started - 5
        line = None
        if restarted and u["version"] == target:
            line = "  %s started; checking that Wi-Fi and the sensor work" % target
        elif u["phase"] == "downloading":
            line = "  installing: %d%%" % (u["progress"] // 10 * 10)
        elif u["phase"] in ("checking", "restarting"):
            line = "  " + u["phase"]
        elif fresh and any(w in u["message"] for w in ("failed", "went back", "Nothing to install")):
            fail("Not installed: " + u["message"])
        if line and line != last:
            say(line)
            last = line
        time.sleep(1)
    fail("Gave up after 10 minutes; see Settings > Updates on the monitor's web page.")


# --- dev: push a build ---

def make_key():
    if os.path.exists(KEY_FILE):
        fail("include/ota_push_key.h already exists; delete it first to make a new key.")
    with open(KEY_FILE, "w", encoding="utf-8", newline="\n") as f:
        f.write("#pragma once\n\n"
                "// Signs builds pushed to the monitor (tools/push_update.py). Gitignored:\n"
                "// never commit or share it. A build made with it teaches it to the monitor.\n"
                "#define OTA_PUSH_KEY \"%s\"\n" % secrets.token_hex(32))
    say("Made include/ota_push_key.h. Flash a build over USB once so the monitor learns it.")


def read_key():
    try:
        text = open(KEY_FILE, encoding="utf-8").read()
    except FileNotFoundError:
        fail("No include/ota_push_key.h. Run  python tools/push_update.py --make-key  and flash a "
             "build over USB once, so the monitor learns the key.")
    m = re.search(r'#define\s+OTA_PUSH_KEY\s+"([0-9a-f]{64})"', text)
    if not m:
        fail("include/ota_push_key.h has no OTA_PUSH_KEY of 64 hex characters.")
    return m.group(1)


def build_version(path):
    header = os.path.join(os.path.dirname(path), "generated", "fw_version.h")
    try:
        m = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', open(header, encoding="utf-8").read())
    except FileNotFoundError:
        m = None
    if not m:
        fail("Cannot tell the build's version (no %s); pass --version." % header)
    return m.group(1)


def push(host, image, version, key):
    sha = hashlib.sha256(image).hexdigest()
    now = int(time.time())
    signed = "%s\n%d\n%s\n%d" % (version, len(image), sha, now)
    signature = hmac.new(key.encode(), signed.encode(), hashlib.sha256).hexdigest()
    address = socket.getaddrinfo(host, PUSH_PORT, socket.AF_INET, socket.SOCK_STREAM)[0][4]
    try:
        sock = socket.create_connection(address, timeout=15)
    except OSError as e:
        fail("The monitor does not take pushes on port %d (%s). Is it running a build that "
             "knows the push key?" % (PUSH_PORT, e))
    head = ("POST /firmware HTTP/1.1\r\nHost: %s\r\nContent-Type: application/octet-stream\r\n"
            "Content-Length: %d\r\nX-Version: %s\r\nX-SHA256: %s\r\nX-Time: %d\r\n"
            "X-Signature: %s\r\nExpect: 100-continue\r\nConnection: close\r\n\r\n"
            % (host, len(image), version, sha, now, signature))
    sock.sendall(head.encode())
    answers = sock.makefile("rb")

    def final_answer():
        status = answers.readline().decode(errors="replace").strip()
        rest = answers.read().decode(errors="replace")
        return status, rest.split("\r\n\r\n", 1)[-1].strip()

    status = answers.readline().decode(errors="replace").strip()
    if not status.startswith("HTTP/1.1 100"):
        rest = answers.read().decode(errors="replace")
        fail("The monitor refused it: %s (%s)" % (rest.split("\r\n\r\n", 1)[-1].strip(), status))
    while answers.readline() not in (b"\r\n", b"\n", b""):
        pass

    say("Sending %s (%d KB)..." % (version, len(image) // 1024))
    sent, shown, t0 = 0, -1, time.time()
    sock.settimeout(60)
    try:
        while sent < len(image):
            sock.sendall(image[sent:sent + 16384])
            sent = min(sent + 16384, len(image))
            if 100 * sent // len(image) // 10 != shown:
                shown = 100 * sent // len(image) // 10
                say("  sent %d%%" % (shown * 10))
        status, body = final_answer()
    except OSError as e:
        fail("The transfer broke off (%s); see Settings > Updates on the web page." % e)
    sock.close()
    if not status.startswith("HTTP/1.1 200"):
        fail("Not installed: %s (%s)" % (body, status))
    say("Sent in %.0f s; the monitor checked it: %s" % (time.time() - t0, body))


def run_dev(args):
    path = args.target or DEFAULT_BIN
    if not os.path.exists(path):
        fail("No %s; build first (pio run), or use  pio run -t ota." % path)
    version = args.version or build_version(path)
    key = read_key()
    image = open(path, "rb").read()
    u = wait_until_settled(args.host)
    uptime = reachable_state(args.host)["uptimeS"]
    if not u.get("push"):
        fail("The monitor at %s does not take pushes yet: flash a build made with "
             "include/ota_push_key.h over USB once." % args.host)
    say("Monitor %s runs %s; pushing %s." % (args.host, u["version"], version))
    started = time.time()
    push(args.host, image, version, key)
    follow(args.host, version, started, uptime)


# --- release: install the GitHub release now ---

def repo():
    text = open(os.path.join(ROOT, "include", "config.h"), encoding="utf-8").read()
    return re.search(r'kUpdateRepo\s*=\s*"([^"]+)"', text).group(1)


def newest_tag():
    out = subprocess.run(["git", "-C", ROOT, "tag", "--list", "v*", "--sort=-v:refname"],
                         capture_output=True, text=True).stdout.split()
    tags = [t for t in out if RELEASE.match(t)]
    if not tags:
        fail("No vX.Y.Z tag in this repository.")
    return tags[0]


def latest_release(name):
    url = "https://github.com/%s/releases/latest/download/manifest.json" % name
    try:
        return json.loads(urllib.request.urlopen(url, timeout=20).read()).get("version")
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return None
        raise
    except urllib.error.URLError:
        return None


def run_release(args):
    tag = args.target or newest_tag()
    if not RELEASE.match(tag):
        fail("%s is not a vX.Y.Z release tag." % tag)
    name = repo()
    deadline = time.time() + 20 * 60
    said = False
    while latest_release(name) != tag:
        if time.time() > deadline:
            fail("GitHub has not published %s after 20 minutes: is the tag pushed, and did the "
                 "workflow pass? https://github.com/%s/actions" % (tag, name))
        if not said:
            say("Waiting for GitHub to publish %s (about 4 minutes after the tag is pushed)..." % tag)
            said = True
        time.sleep(15)
    say("GitHub has %s." % tag)
    u = wait_until_settled(args.host)
    if u["version"] == tag:
        say("The monitor already runs %s." % tag)
        return
    say("Monitor %s runs %s; installing %s." % (args.host, u["version"], tag))
    uptime = reachable_state(args.host)["uptimeS"]
    started = time.time()
    r = post(args.host, "/api/update", {"action": "install"})
    if not r.get("ok"):
        fail("The monitor refused: %s" % r.get("error", r))
    follow(args.host, tag, started, uptime)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("mode", nargs="?", choices=["dev", "release"])
    p.add_argument("target", nargs="?", help="dev: firmware .bin; release: tag (default newest)")
    p.add_argument("--host", default=os.environ.get("SEN66_HOST", "sen66-air-monitor.local"))
    p.add_argument("--version", help="dev: the build's version, if not next to the .bin")
    p.add_argument("--make-key", action="store_true", help="create include/ota_push_key.h")
    args = p.parse_args()
    if args.make_key:
        make_key()
    elif args.mode == "dev":
        run_dev(args)
    elif args.mode == "release":
        run_release(args)
    else:
        p.print_help()


if __name__ == "__main__":
    main()
