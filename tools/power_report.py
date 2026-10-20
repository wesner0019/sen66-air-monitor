"""Per-step averages from a -DPOWER_TEST run (see README "Measuring power").

Takes the board's log from serial_log.py (for the "[power] step" times) and
the meter log from km003c.py, and averages the meter over the last 20 s of
each step, when the meter has settled.

  python power_report.py board.log meter.csv
"""
import csv
import re
import statistics
import sys

STEP_S, READ_S = 40, 20  # power_test.cpp: kStepMs, kReadWindowMs


def secs(hms):
    h, m, s = hms.split(":")
    return int(h) * 3600 + int(m) * 60 + float(s)


steps = []  # (start, name)
done = None
for line in open(sys.argv[1], encoding="utf-8", errors="replace"):
    m = re.match(r"(\d\d:\d\d:\d\d) \[power\] step \d+/\d+: (.*)", line)
    if m:
        steps.append((secs(m.group(1)), m.group(2).strip()))
    elif "[power] test done" in line:
        done = secs(line[:8])

rows = [(secs(r["time"]), float(r["vbus_v"]), float(r["ibus_ma"]), float(r["power_w"]))
        for r in csv.DictReader(open(sys.argv[2]))]

print(f"{'step':<26}{'mA @5V':>9}{'+-':>6}{'W':>8}{'saves mA':>10}{'saves W':>9}{'n':>5}")
prev = None
for start, name in steps:
    # Serial stamps are whole seconds; read the last READ_S s of the step.
    window = [r for r in rows if start + STEP_S - READ_S <= r[0] < start + STEP_S]
    if not window:
        print(f"{name:<26} no meter rows")
        continue
    ma = statistics.mean(r[2] for r in window)
    sd = statistics.pstdev(r[2] for r in window)
    w = statistics.mean(r[3] for r in window)
    saves = f"{prev[0] - ma:10.1f}{prev[1] - w:9.3f}" if prev else ""
    print(f"{name:<26}{ma:9.1f}{sd:6.1f}{w:8.3f}{saves}{len(window):5d}")
    prev = (ma, w)
if steps and rows:
    v = statistics.mean(r[1] for r in rows)
    print(f"\nVBUS mean {v:.3f} V; {len(rows)} meter rows")
