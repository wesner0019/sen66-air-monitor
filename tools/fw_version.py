# PlatformIO pre-build script: stamps the firmware version into
# $BUILD_DIR/generated/fw_version.h (included only by src/ota.cpp, so a new
# version rebuilds one file, not the project).
#
# The version is $FW_VERSION when set (the release workflow sets it to the
# git tag, e.g. v1.2.0), else `git describe` (a build on a clean checkout of a
# tag reads as that release; anything else, e.g. v1.2.0-3-gabc1234-dirty, is
# a development build, which never installs updates by itself).
import os
import subprocess

Import("env")  # noqa: F821 (provided by PlatformIO)


def version():
    v = os.environ.get("FW_VERSION", "").strip()
    if v:
        return v
    try:
        return subprocess.run(
            ["git", "describe", "--tags", "--always", "--dirty"],
            cwd=env["PROJECT_DIR"], capture_output=True, text=True, check=True,  # noqa: F821
        ).stdout.strip() or "unknown"
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


v = version()
if not all(c.isalnum() or c in ".-+_" for c in v) or len(v) > 31:
    raise SystemExit("fw_version.py: unusable version %r" % v)
gen = os.path.join(env.subst("$BUILD_DIR"), "generated")  # noqa: F821
os.makedirs(gen, exist_ok=True)
path = os.path.join(gen, "fw_version.h")
text = '#pragma once\n#define FW_VERSION "%s"\n' % v
old = open(path).read() if os.path.exists(path) else None
if old != text:
    with open(path, "w") as f:
        f.write(text)
env.Append(CPPPATH=[gen])  # noqa: F821
print("Firmware version:", v)
