#!/usr/bin/env python3
"""Decode replay files with an independent decoder (pyModeS >= 3) and compare every frame
with the trace point it was built from.

  python3 -m venv /tmp/v && /tmp/v/bin/pip install pyModeS
  /tmp/v/bin/python eval/crosscheck_replay.py data/raw/replay/*.avr

For each file: every frame must pass CRC; every position (global CPR, even+odd) must land
within 10 m of the recorded point; altitude within 12.5 ft (half a 25 ft step); ground speed
within 1.5 kt (pyModeS truncates to whole knots; components are rounded); callsign identical. pyModeS's batch mode blanks a velocity frame when it disagrees
with the speed implied by successive positions; such frames are counted, then decoded alone. Prints one line per file and exits 1 on any mismatch.
"""
import math
import sys

import pyModeS


def load_points(csv_path):
    pts = {}
    with open(csv_path) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            t, icao, lat, lon, alt, gs, trk, vr, cs, cat = line.rstrip("\n").split(",")
            pts[(round(float(t), 3), icao.upper())] = {
                "lat": float(lat), "lon": float(lon), "alt": None if alt == "ground" else int(alt),
                "gs": float(gs) if gs else None, "cs": cs.strip(),
            }
    return pts


def check(avr_path):
    pts = load_points(avr_path[:-4] + ".points.csv")
    msgs, times = [], []
    with open(avr_path) as f:
        for line in f:
            if line.startswith("@"):
                msgs.append(line[13:-2] if line.endswith(";\n") else line[13:].rstrip(";\n"))
                times.append(int(line[1:13], 16) / 12e6)
    out = pyModeS.decode(msgs, timestamps=times)
    bad, worst_m, npos, flagged = [], 0.0, 0, 0
    for msg, t, d in zip(msgs, times, out):
        if not d.get("crc_valid"):
            bad.append("crc " + msg)
            continue
        p = pts.get((round(t, 3), d["icao"]))
        if p is None:
            bad.append("no source point for %s at %.3f" % (msg, t))
            continue
        tc = d.get("typecode")
        if 9 <= tc <= 18:
            if abs(d["altitude"] - p["alt"]) > 12.5:
                bad.append("alt %s %s vs %s" % (msg, d["altitude"], p["alt"]))
            if d.get("latitude") is not None:
                npos += 1
                dn = (d["latitude"] - p["lat"]) * 111195.0
                de = (d["longitude"] - p["lon"]) * 111195.0 * math.cos(math.radians(p["lat"]))
                err = math.hypot(dn, de)
                worst_m = max(worst_m, err)
                if err > 10.0:
                    bad.append("pos %s off %.1f m" % (msg, err))
        elif tc == 19:
            if d.get("velocity_mismatch"):
                flagged += 1
                d = pyModeS.decode(msg)  # stateless decode of the same frame
            if p["gs"] is not None and abs(d["groundspeed"] - p["gs"]) > 1.5:
                bad.append("gs %s %s vs %s" % (msg, d["groundspeed"], p["gs"]))
        elif 1 <= tc <= 4:
            if d["callsign"].strip() != p["cs"][:8].strip():
                bad.append("callsign %s %r vs %r" % (msg, d["callsign"], p["cs"]))
    print("%s  frames %d  positions decoded %d  worst %.2f m  mismatches %d"
          "  (velocity frames pyModeS flagged as disagreeing with position change: %d)" % (
              avr_path, len(msgs), npos, worst_m, len(bad), flagged))
    for b in bad[:5]:
        print("   ", b)
    return not bad


def main(paths):
    ok = all([check(p) for p in paths])
    return 0 if ok and paths else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
