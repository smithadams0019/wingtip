#!/usr/bin/env python3
"""Write one DF17 replay file per replayable encounter (docs/replay-format.md).

  make -C eval/df17enc                     # builds build/eval/trace2avr
  python3 eval/make_replays.py             # -> data/raw/replay/<id>.avr (not committed)
  python3 eval/make_replays.py --pairs results/dca_pairs.json

Only points the aircraft broadcast itself (ADS-B Exchange source "adsb_icao") go into a replay:
an ADS-B In receiver hears those and nothing else. Each kept trace point becomes frames at its
recorded time; nothing is interpolated.
"""
import argparse
import json
import os
import subprocess
import sys

import encounters as enc

TRACE2AVR = os.path.join(enc.ROOT, "build", "eval", "trace2avr")
OUT_DIR = os.path.join(enc.ROOT, "data", "raw", "replay")


def csv_rows(points, icao, t0, t1, tstart):
    rows = []
    for p in points:
        if not (t0 <= p["t"] <= t1) or p["source"] != "adsb_icao":
            continue
        alt = p["alt"] if isinstance(p["alt"], (int, float)) else "ground"
        if alt != "ground" and not (-1000 <= alt <= 50175):
            continue
        fmt = lambda v, nd: "" if v is None else ("%.*f" % (nd, v))  # noqa: E731
        cs = "".join(c for c in (p["callsign"] or "").upper() if c.isalnum() or c == " ")[:8]
        rows.append((p["t"] - tstart, "%.3f,%s,%.6f,%.6f,%s,%s,%s,%s,%s,%s" % (
            p["t"] - tstart, icao, p["lat"], p["lon"], alt if alt == "ground" else int(round(alt)),
            fmt(p["gs"], 1), fmt(p["track"], 2), fmt(p["vrate"], 0), cs, p["category"] or "")))
    return rows


def build(day, rec, out_dir):
    t0, t1 = rec["replay_window_unix"]
    own, intr = rec["ownship"], rec["intruder"]
    rows = []
    for icao in (own, intr):
        tr = enc.load_points(day, icao)
        rows += csv_rows(tr["points"], icao, t0, t1, t0)
    rows.sort(key=lambda r: r[0])
    header = [
        "# wingtip-replay 1",
        "# source adsbexchange-sample trace_full %s (re-encoded DF17, ADS-B points only)" % day,
        "# t0_unix %.3f" % t0,
        "# ownship %s" % own,
        "# intruder %s" % intr,
    ]
    if "first_ra_unix" in rec:
        header.append("# ra_unix %.3f" % rec["first_ra_unix"])
    op = rec.get("nearest_operation")
    if op:
        header.append("# elev_ft %d" % op["field_elev_ft"])
        header.append("# elev_from %s %s %d" % (op["airport"], op["operation"], op["unix"]))
    if rec.get("closest_approach"):
        header.append("# cpa_unix %.3f" % rec["closest_approach"]["unix"])
    header.append("# encounter %s" % rec["id"])
    src = "\n".join(header + [r[1] for r in rows]) + "\n"
    path = os.path.join(out_dir, rec["id"] + ".avr")
    with open(path, "w") as f:
        subprocess.run([TRACE2AVR], input=src, text=True, stdout=f, check=True)
    with open(os.path.join(out_dir, rec["id"] + ".points.csv"), "w") as f:
        f.write(src)
    return path, len(rows)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pairs", default=os.path.join(enc.ROOT, "results", "ra_pairs.json"))
    ap.add_argument("--out", default=OUT_DIR)
    ap.add_argument("--only", help="build just this encounter id")
    args = ap.parse_args()
    if not os.access(TRACE2AVR, os.X_OK):
        sys.exit("build the encoder first: make -C eval/df17enc")
    with open(args.pairs) as f:
        doc = json.load(f)
    day = doc.get("day") or doc["command"].split("--day")[-1].strip().split()[0]
    os.makedirs(args.out, exist_ok=True)
    n = 0
    for rec in doc["encounters"]:
        if rec.get("status") != "replayable" or (args.only and rec["id"] != args.only):
            continue
        path, pts = build(day, rec, args.out)
        with open(path) as f:
            frames = sum(1 for line in f if line.startswith("@"))
        print("%s  %d points  %d frames" % (os.path.relpath(path, enc.ROOT), pts, frames))
        n += 1
    print("%d replay files in %s" % (n, os.path.relpath(args.out, enc.ROOT)))


if __name__ == "__main__":
    main()
