#!/usr/bin/env python3
"""False-alert check on normal traffic: aircraft pairs from the same day's cached traces
(2025-01-01, ADS-B Exchange sample, fetched by WP1 into data/raw/adsbx) that were near each
other but never came close.

  python3 src/tools/normal_pairs.py            -> results/wp3/normal_pairs.json

"Near": both airborne, within 5 NM and 2,000 ft of each other at some moment (10 s grid).
"Never close": on a 1 s grid over the whole time they were near, never inside 1 NM
horizontally while inside 1,000 ft vertically (a wider box than the NTSB's 1 NM / 400 ft
close-proximity yardstick). Each such pair is re-encoded to DF17 with WP1's trace2avr (ADS-B
points only) and run through wt_sim twice per mode, once with each aircraft as ownship. A
pair counts as a false alert if either run raises a TA.
"""
import json
import math
import os
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "eval"))
import encounters as enc  # noqa: E402

DAY = "2025-01-01"
TRACE2AVR = os.path.join(ROOT, "build", "eval", "trace2avr")
WT_SIM = os.path.join(ROOT, "build", "host", "wt_sim")
OUT = os.path.join(ROOT, "data", "raw", "replay-normal")
NEAR_NM, NEAR_FT = 5.0, 2000.0
CLOSE_NM, CLOSE_FT = 1.0, 1000.0
GRID_S = 10
MODES = ("combined", "lowalt", "tcas")


def airborne_grid(points):
    g = {}
    for p in points:
        if p["source"] != "adsb_icao" or not isinstance(p["alt"], (int, float)):
            continue
        k = int(p["t"] // GRID_S)
        g.setdefault(k, p)
    return g


def interp(points, t):
    return enc.state_at(points, t, max_gap_s=10.0, adsb_only=True)


def main():
    tdir = os.path.join(ROOT, "data", "raw", "adsbx", DAY, "traces")
    icaos = sorted(f[len("trace_full_"):-5] for f in os.listdir(tdir) if f.startswith("trace_full_"))
    tracks, grids = {}, {}
    for icao in icaos:
        tr = enc.load_points(DAY, icao)
        if tr:
            tracks[icao] = tr["points"]
            grids[icao] = airborne_grid(tr["points"])
    by_slot = {}
    for icao, g in grids.items():
        for k, p in g.items():
            by_slot.setdefault(k, []).append((icao, p))
    near = {}
    for k, lst in by_slot.items():
        for i in range(len(lst)):
            for j in range(i + 1, len(lst)):
                (a, pa), (b, pb) = lst[i], lst[j]
                if abs(pa["alt"] - pb["alt"]) > NEAR_FT:
                    continue
                if enc.range_m(pa["lat"], pa["lon"], pb["lat"], pb["lon"]) > NEAR_NM * enc.NM_M:
                    continue
                key = tuple(sorted((a, b)))
                near.setdefault(key, []).append(k * GRID_S)

    os.makedirs(OUT, exist_ok=True)
    pairs, skipped_close = [], 0
    for (a, b), ts in sorted(near.items()):
        t0, t1 = min(ts) - 120.0, max(ts) + 60.0
        if t1 - t0 > 1800.0:
            t1 = t0 + 1800.0
        pa = [p for p in tracks[a] if t0 - 30 <= p["t"] <= t1 + 30]
        pb = [p for p in tracks[b] if t0 - 30 <= p["t"] <= t1 + 30]
        close, min_nm, t = False, 1e9, t0
        while t <= t1:
            sa, sb = interp(pa, t), interp(pb, t)
            if sa and sb and not sa["ground"] and not sb["ground"]:
                h = enc.range_m(sa["lat"], sa["lon"], sb["lat"], sb["lon"]) / enc.NM_M
                v = abs(sa["alt"] - sb["alt"])
                min_nm = min(min_nm, h)
                if h < CLOSE_NM and v < CLOSE_FT:
                    close = True
                    break
            t += 1.0
        if close:
            skipped_close += 1
            continue
        pid = "normal-%s-%s" % (a, b)
        rows = []
        for icao, pts in ((a, pa), (b, pb)):
            for p in pts:
                if not (t0 <= p["t"] <= t1) or p["source"] != "adsb_icao":
                    continue
                alt = p["alt"] if isinstance(p["alt"], (int, float)) else "ground"
                if alt != "ground" and not (-1000 <= alt <= 50175):
                    continue
                f = lambda v, nd: "" if v is None else ("%.*f" % (nd, v))  # noqa: E731
                cs = "".join(c for c in (p["callsign"] or "").upper() if c.isalnum())[:8]
                rows.append((p["t"] - t0, "%.3f,%s,%.6f,%.6f,%s,%s,%s,%s,%s,%s" % (
                    p["t"] - t0, icao, p["lat"], p["lon"],
                    alt if alt == "ground" else int(round(alt)),
                    f(p["gs"], 1), f(p["track"], 2), f(p["vrate"], 0), cs, p["category"] or "")))
        rows.sort(key=lambda r: r[0])
        src = "# wingtip-replay 1\n# encounter %s\n" % pid + "\n".join(r[1] for r in rows) + "\n"
        path = os.path.join(OUT, pid + ".avr")
        with open(path, "w") as fh:
            subprocess.run([TRACE2AVR], input=src, text=True, stdout=fh, check=True)
        res = {"id": pid, "a": a, "b": b, "min_range_nm": round(min_nm, 3),
               "window_s": round(t1 - t0, 1)}
        for mode in MODES:
            tas = 0
            for own in (a, b):
                out = subprocess.run([WT_SIM, "-m", mode, "-o", own, path], capture_output=True,
                                     text=True, check=True).stdout
                tas += sum(1 for line in out.splitlines() if line.startswith("TA "))
            res["ta_" + mode] = tas
        pairs.append(res)
        print(pid, res["min_range_nm"], *(res["ta_" + m] for m in MODES), flush=True)

    summary = {m: {"pairs": len(pairs), "pairs_with_ta": sum(1 for p in pairs if p["ta_" + m])}
               for m in MODES}
    doc = {
        "generated_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        "command": "python3 src/tools/normal_pairs.py",
        "day": DAY,
        "definition": __doc__.strip(),
        "aircraft_traces": len(tracks),
        "near_pairs": len(near),
        "near_pairs_that_came_close_excluded": skipped_close,
        "summary": summary,
        "pairs": pairs,
    }
    os.makedirs(os.path.join(ROOT, "results", "wp3"), exist_ok=True)
    with open(os.path.join(ROOT, "results", "wp3", "normal_pairs.json"), "w") as fh:
        json.dump(doc, fh, indent=1)
    print(json.dumps(summary, indent=1))


if __name__ == "__main__":
    main()
