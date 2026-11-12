"""Wood-grain colour bands for Bambu Studio G-code: varies the nozzle temperature with height.

Only for wood-filled filament, which prints darker when hotter. Plain PLA does
not change colour, so this does nothing useful for it.

As a Bambu Studio post-processing script (Process > Others > Post-processing
scripts), one line; Bambu Studio adds the sliced file's path and runs it at
the end of slicing:

  "C:\\path\\to\\python.exe" "C:\\path\\to\\woodgrain_bambu.py" --filament 1,5 --min 205 --max 235 --grain 3

By hand, to see the bands without changing anything:

  python woodgrain_bambu.py --dry-run plate.gcode

The idea is Jeremie Francois's "wood" script
(https://github.com/MoonCactus/gcode_postprocessors). That one is written for
single-nozzle RepRap G-code: it deletes every M104 in the file and writes its
own commands above the header. On a Bambu printer that removes the heat-up,
the nozzle pre-cool and reheat around each filament change, and the commands
that turn the hotends off. This script only adds to the print itself:

- after each layer change, `M104 S<temp>` for that height, while one of the
  chosen filaments is the one loaded (`--filament 1,5` for two wood colours);
- after a filament change to one of them, the same, and Bambu Studio's own
  "back to print temperature" commands for it get that temperature instead;
- nothing before the end of the start G-code or after the start of the end
  G-code is touched, and no line is removed.

The first `--skip` mm print at the filament's own temperature, for adhesion.
The temperatures must lie inside the filament profile's nozzle range.
"""
import argparse
import math
import os
import random
import re
import sys
import tempfile

START = "; MACHINE_START_GCODE_END"
END = "; MACHINE_END_GCODE_START"
MARK = "; woodgrain_bambu:"


def config_list(lines, key):
    """Values of a `; key = a,b,c` line in the config block, or None."""
    prefix = "; %s =" % key
    for line in lines:
        if line.startswith(prefix):
            return [v.strip().strip('"') for v in line[len(prefix):].strip().split("," if key != "filament_settings_id" else ";")]
        if line.startswith("; CONFIG_BLOCK_END"):
            break
    return None


class Noise:
    """Smooth 1-D noise, two octaves, in about -1..1."""

    def __init__(self, seed):
        self.rnd = random.Random(seed)
        self.lattice = {}

    def at(self, i):
        if i not in self.lattice:
            self.lattice[i] = self.rnd.uniform(-1, 1)
        return self.lattice[i]

    def smooth(self, x):
        i = math.floor(x)
        t = x - i
        t = t * t * t * (t * (t * 6 - 15) + 10)
        return self.at(i) + t * (self.at(i + 1) - self.at(i))

    def fractal(self, x, octaves=2, persistence=0.7):
        value = total = 0.0
        amplitude = 1.0
        for _ in range(octaves):
            value += amplitude * self.smooth(x)
            total += amplitude
            amplitude *= persistence
            x = x * 2 + 17.3
        return value / total


def ring_curve(heights, grain, bands, spikiness, seed):
    """0..1 per height: slow noise folded into bands, so rings end on a sharp edge."""
    noise = Noise(seed)
    raw = {}
    for z in heights:
        v = bands * noise.fractal(z / (grain * 2))
        raw[z] = (v - math.floor(v)) ** spikiness
    lo, hi = min(raw.values()), max(raw.values())
    span = (hi - lo) or 1.0
    return {z: (v - lo) / span for z, v in raw.items()}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("gcode", help="the sliced G-code file; changed in place")
    ap.add_argument("--filament", default="1",
                    help="the wood filament's number in the project (1 = first); several as 1,5")
    ap.add_argument("--min", type=float, default=205, dest="tmin", help="coolest (lightest) nozzle temperature, C")
    ap.add_argument("--max", type=float, default=235, dest="tmax", help="hottest (darkest) nozzle temperature, C")
    ap.add_argument("--grain", type=float, default=3.0, help="average ring spacing, mm")
    ap.add_argument("--bands", type=float, default=3.0, help="how often the noise folds over; more = more rings")
    ap.add_argument("--spikiness", type=float, default=1.0, help="> 1 makes the dark rings thinner")
    ap.add_argument("--skip", type=float, default=0.6, help="height printed at the filament's own temperature first, mm")
    ap.add_argument("--seed", type=int, default=1, help="another number gives another pattern")
    ap.add_argument("--report", default=os.path.join(tempfile.gettempdir(), "woodgrain_last_run.txt"),
                    help="where to write the height/temperature chart")
    ap.add_argument("--dry-run", action="store_true", help="print the chart and change nothing")
    # A line pasted with a trailing ";" would otherwise reach us as "--grain 3;".
    args = ap.parse_args([a.rstrip(";") if a != ";" else a for a in sys.argv[1:] if a != ";"])

    with open(args.gcode, "r", encoding="utf-8", errors="surrogateescape", newline="") as f:
        lines = f.read().splitlines(keepends=True)
    eol = "\r\n" if lines and lines[0].endswith("\r\n") else "\n"

    def bare(i):
        return lines[i].strip()

    start = next((i for i in range(len(lines)) if bare(i).startswith(START)), None)
    end = next((i for i in range(len(lines)) if bare(i).startswith(END)), None)
    if start is None or end is None or end <= start:
        sys.exit("woodgrain_bambu: not Bambu Studio G-code (no start/end G-code markers); left unchanged")
    if any(l.startswith(MARK) for l in lines[start:start + 5]):
        print("woodgrain_bambu: already applied; left unchanged")
        return

    try:
        chosen = sorted({int(v) for v in args.filament.split(",")})
    except ValueError:
        sys.exit("woodgrain_bambu: --filament takes numbers such as 1 or 1,5; left unchanged")
    used = []
    for line in lines[:40]:  # header: "; filament: 1,2"
        if line.startswith("; filament:"):
            used = [v.strip() for v in line.split(":", 1)[1].split(",")]
    if used:
        chosen = [n for n in chosen if str(n) in used]
        if not chosen:
            print("woodgrain_bambu: filament %s is not used on this plate; left unchanged" % args.filament)
            return

    normal = config_list(lines, "nozzle_temperature")
    low = config_list(lines, "nozzle_temperature_range_low")
    high = config_list(lines, "nozzle_temperature_range_high")
    names = config_list(lines, "filament_settings_id")
    own_temp = {}  # filament index -> pattern for the slicer's M104 at that filament's print temperature
    labels = []
    for n in chosen:
        t = n - 1
        if not normal or t >= len(normal):
            sys.exit("woodgrain_bambu: no nozzle temperature for filament %d in the file; left unchanged" % n)
        name = names[t] if names and t < len(names) else "filament %d" % n
        if low and high and t < len(low) and t < len(high):
            lo_c, hi_c = float(low[t]), float(high[t])
            if args.tmin < lo_c or args.tmax > hi_c:
                sys.exit("woodgrain_bambu: %g-%g C is outside %s's nozzle range of %g-%g C; left unchanged"
                         % (args.tmin, args.tmax, name, lo_c, hi_c))
        own_temp[t] = re.compile(r"^(\s*M104\b[^;]*?\bS)%d(\b.*)$" % int(float(normal[t])), re.S)  # not in a comment
        labels.append("%d (%s)" % (n, name))
    label = "filament " + ", ".join(labels)
    normal_c = int(float(normal[chosen[0] - 1]))
    if args.tmin >= args.tmax:
        sys.exit("woodgrain_bambu: --min must be below --max; left unchanged")

    # Layer heights, then a temperature for each one above the skipped start.
    heights = []
    for i in range(start, end):
        if bare(i) == "; CHANGE_LAYER" and i + 1 < end and bare(i + 1).startswith("; Z_HEIGHT:"):
            heights.append(float(bare(i + 1).split(":", 1)[1]))
    if not heights:
        sys.exit("woodgrain_bambu: no layer changes found; left unchanged")
    curve = ring_curve(heights, args.grain, args.bands, args.spikiness, args.seed)
    temps = {z: (None if z <= args.skip + 1e-6 else int(round(args.tmin + curve[z] * (args.tmax - args.tmin))))
             for z in heights}

    # The filament loaded when the print starts: the last completed change before it.
    active = None
    for i in range(start):
        m = re.match(r"M621 S(\d+)A", bare(i))
        if m:
            active = int(m.group(1))

    out = lines[:start + 1]
    out.append("%s %s, %g-%g C, grain %g mm, seed %d%s"
               % (MARK, label, args.tmin, args.tmax, args.grain, args.seed, eol))
    wanted = None   # this layer's temperature, None while in the skipped start
    sent = None     # what the nozzle was last told
    added = swapped = 0
    i = start + 1
    while i < end:
        line = lines[i]
        text = line.strip()
        out.append(line)
        m = re.match(r"M621 S(\d+)A", text)
        if m:
            active = int(m.group(1))
            sent = None
        elif text == "; CHANGE_LAYER" and i + 1 < end and bare(i + 1).startswith("; Z_HEIGHT:"):
            z = float(bare(i + 1).split(":", 1)[1])
            wanted = temps[z]
            out.append(lines[i + 1])
            i += 1
            if i + 1 < end and bare(i + 1).startswith("; LAYER_HEIGHT:"):
                out.append(lines[i + 1])
                i += 1
            if active in own_temp and wanted is not None and wanted != sent:
                out.append("M104 S%d ; woodgrain z%g%s" % (wanted, z, eol))
                sent = wanted
                added += 1
        elif text == "; FilamentChangeGCodeEnd":
            if active in own_temp and wanted is not None:
                out.append("M104 S%d ; woodgrain, after the filament change%s" % (wanted, eol))
                sent = wanted
                added += 1
        elif active in own_temp and wanted is not None and text.startswith("M104"):
            m = own_temp[active].match(line)
            if m:  # the slicer returning this filament to its print temperature
                out[-1] = "%s%d%s" % (m.group(1), wanted, m.group(2))
                sent = wanted
                swapped += 1
        i += 1
    out.extend(lines[end:])

    chart = ["woodgrain_bambu: %s, %g-%g C, grain %g mm, seed %d"
             % (label, args.tmin, args.tmax, args.grain, args.seed),
             "%d layers; %d temperature commands added, %d of the slicer's own adjusted; no line removed"
             % (len(heights), added, swapped), ""]
    for z in heights:
        t = temps[z]
        if t is None:
            chart.append("z %6.2f  %3d C  (filament's own temperature)" % (z, normal_c))
        else:
            n = int(round(30 * (t - args.tmin) / (args.tmax - args.tmin)))
            chart.append("z %6.2f  %3d C  %s" % (z, t, "#" * n + "." * (30 - n)))
    report = "\n".join(chart) + "\n"

    if args.dry_run:
        sys.stdout.write(report)
        return
    try:
        with open(args.report, "w", encoding="utf-8") as f:
            f.write(report)
    except OSError:
        pass  # the chart is a convenience; the print does not depend on it
    tmp = args.gcode + ".woodgrain.tmp"
    with open(tmp, "w", encoding="utf-8", errors="surrogateescape", newline="") as f:
        f.writelines(out)
    os.replace(tmp, args.gcode)
    print(chart[1])


if __name__ == "__main__":
    main()
