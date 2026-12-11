#!/usr/bin/env python3
"""Separation ladder for the DCA minute (dca-190114) quoted in submission/devpost.md.

  python3 submission/tools/ladder.py > results/panel/secure-dca-190114/ladder.txt

Range and vertical gap are interpolated linearly between the recorded trace points in
data/raw/replay/dca-190114-a53774-a46ef4.points.csv (src 0 = t0_unix 1735757834 = 18:57:14Z).
Where the panel was captured on the guest (panel-0*.txt beside this file), its own line is
printed too: that is what was on the glass.
"""
import math
import os
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
CSV = os.path.join(ROOT, "data", "raw", "replay", "dca-190114-a53774-a46ef4.points.csv")
PANEL = os.path.join(ROOT, "results", "panel", "secure-dca-190114")
T0 = 1735757834.0
RUNGS = [(120.0, "outside the 6 nm ring"), (166.0, "hollow diamond -13 on the glass (take frame, src 165.9)"),
         (205.59, "TA by zone (alert log TA 205.590)"), (220.98, "TCAS test trips too (BY TCAS)"),
         (240.0, "closest approach (results/dca_pairs.json)"), (245.6, "clear (alert log CLR 245.600)")]


def load():
    rows = {}
    for line in open(CSV):
        if line.startswith("#") or not line.strip():
            continue
        t, icao, lat, lon, alt = line.split(",")[:5]
        if alt != "ground":
            rows.setdefault(icao.lower(), []).append((float(t), float(lat), float(lon), int(alt)))
    return rows


def at(r, t):
    for a, b in zip(r, r[1:]):
        if a[0] <= t <= b[0]:
            f = (t - a[0]) / (b[0] - a[0]) if b[0] > a[0] else 0.0
            return [a[i] + f * (b[i] - a[i]) for i in (1, 2, 3)]
    return None


def main():
    rows = load()
    own, intr = rows["a53774"], rows["a46ef4"]
    panel = {}
    for n in sorted(os.listdir(PANEL)):
        if n.startswith("panel-0") and n.endswith(".txt"):
            lines = open(os.path.join(PANEL, n)).read().splitlines()
            panel.setdefault(round(float(lines[2].split()[1]), 2), lines[3])
    print("# src_s  utc        range_nm  gap_ft  own_ft  heli_ft  note")
    for src, note in RUNGS:
        o, i = at(own, src), at(intr, src)
        dn = (o[0] - i[0]) * 60.0
        de = (o[1] - i[1]) * 60.0 * math.cos(math.radians(o[0]))
        utc = time.strftime("%H:%M:%S", time.gmtime(T0 + src))
        print("%7.2f  %sZ  %6.2f  %6.0f  %6.0f  %7.0f  %s" % (src, utc, math.hypot(dn, de), o[2] - i[2], o[2], i[2], note))
        if round(src, 2) in panel:
            print("         panel on glass: " + panel[round(src, 2)])


if __name__ == "__main__":
    main()
