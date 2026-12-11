#!/usr/bin/env python3
"""Find helicopter/airplane close-proximity pairs around Washington National (DCA) in one day
of ADS-B Exchange sample data, using the NTSB's yardstick from report AIR-25-01: lateral
separation under 1 nm and vertical separation under 400 ft.

  python3 eval/dca_pairs.py --day 2025-01-01            -> results/dca_pairs.json

Steps
  1. Scan the day's readsb-hist snapshots every --step seconds and note every aircraft seen
     airborne within SCAN_RADIUS_NM of DCA below SCAN_CEILING_FT (filtered extract cached in
     data/raw/adsbx/<day>/dca_scan.json, the snapshots themselves are not kept).
  2. Add every aircraft with a takeoff or landing at KDCA in the day's operations list.
  3. Fetch each candidate's full trace; helicopters are emitter category A7 or an ICAO type
     designator whose description starts with "H" (helicopter) in the trace metadata.
  4. For every helicopter x airplane pair, step through the seconds when both are airborne
     within PAIR_RADIUS_NM of DCA, and keep runs where lateral < 1 nm and vertical < 400 ft.

Each event records the trace sources (adsb_icao = the aircraft's own ADS-B broadcast; mlat =
located by ground receivers, not broadcast). An ADS-B In receiver sees only the first kind,
so `both_broadcast_adsb` says whether Wingtip could see the pair at all.
"""
import argparse
import concurrent.futures as cf
import csv
import datetime as dt
import gzip
import json
import math
import os
import sys

import encounters as enc
import adsbx

DCA = (38.8512, -77.0402)
SCAN_RADIUS_NM = 8.0
SCAN_CEILING_FT = 3500
PAIR_RADIUS_NM = 6.0
LATERAL_NM = 1.0
VERTICAL_FT = 400
WINDOW_BEFORE_S = 240.0
WINDOW_AFTER_S = 60.0


def dist_nm(lat, lon):
    return enc.range_m(lat, lon, DCA[0], DCA[1]) / enc.NM_M


def scan_slot(day, slot):
    h = adsbx.hist_nocache(day, slot)
    if not h:
        return slot, None
    seen = []
    for a in h.get("aircraft", []):
        lat, lon, alt = a.get("lat"), a.get("lon"), a.get("alt_baro")
        if lat is None or not isinstance(alt, (int, float)) or alt > SCAN_CEILING_FT:
            continue
        if dist_nm(lat, lon) <= SCAN_RADIUS_NM:
            seen.append({"hex": a.get("hex"), "category": a.get("category"), "t": a.get("t"),
                         "alt": alt, "type": a.get("type")})
    return slot, seen


def scan(day, step_s, workers):
    path = os.path.join(adsbx.RAW, day, "dca_scan.json")
    cache = {}
    if os.path.exists(path):
        with open(path) as f:
            cache = json.load(f)
    if cache.get("step_s") == step_s and cache.get("complete"):
        return cache
    slots = ["%02d%02d%02d" % (s // 3600, s // 60 % 60, s % 60) for s in range(0, 86400, step_s)]
    done = cache.get("slots", {}) if cache.get("step_s") == step_s else {}
    todo = [s for s in slots if s not in done]
    with cf.ThreadPoolExecutor(max_workers=workers) as ex:
        for i, (slot, seen) in enumerate(ex.map(lambda s: scan_slot(day, s), todo)):
            done[slot] = seen
            if i % 50 == 0:
                print("scan %d/%d" % (len(done), len(slots)), file=sys.stderr, flush=True)
                _save(path, {"step_s": step_s, "slots": done, "complete": False})
    out = {"step_s": step_s, "slots": done, "complete": True}
    _save(path, out)
    return out


def _save(path, doc):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".part"
    with open(tmp, "w") as f:
        json.dump(doc, f)
    os.replace(tmp, path)


def dca_operations(day):
    out = set()
    with gzip.open(adsbx.operations_path(day), "rt", newline="") as f:
        for row in csv.DictReader(f):
            if row["airport"] == "KDCA":
                out.add(row["icao"].lower())
    return out


def is_helicopter(meta, categories):
    desc = (meta.get("desc") or "").upper()
    return "A7" in categories or desc.startswith("HELI") or meta.get("t") in {
        "H60", "UH1", "H47", "B06", "B407", "B412", "B429", "EC35", "EC45", "EC30", "AS50", "A139",
        "A109", "S76", "R44", "R22", "AS65", "H500"}


def per_second(points, max_gap_s=10.0):
    """{whole second: (lat, lon, alt)} for seconds when the aircraft was airborne within
    PAIR_RADIUS_NM of DCA, interpolated between trace points no more than max_gap_s apart."""
    out = {}
    for p, q in zip(points, points[1:]):
        if not isinstance(p["alt"], (int, float)) or not isinstance(q["alt"], (int, float)):
            continue
        if q["t"] - p["t"] > max_gap_s or q["t"] <= p["t"]:
            continue
        if min(dist_nm(p["lat"], p["lon"]), dist_nm(q["lat"], q["lon"])) > PAIR_RADIUS_NM + 1:
            continue
        for t in range(math.ceil(p["t"]), math.floor(q["t"]) + 1):
            w = (t - p["t"]) / (q["t"] - p["t"])
            lat = p["lat"] + w * (q["lat"] - p["lat"])
            lon = p["lon"] + w * (q["lon"] - p["lon"])
            if dist_nm(lat, lon) <= PAIR_RADIUS_NM:
                out[t] = (lat, lon, p["alt"] + w * (q["alt"] - p["alt"]))
    return out


def find_events(h_sec, p_sec):
    """Runs of seconds with lateral < 1 nm and vertical < 400 ft, both within PAIR_RADIUS_NM."""
    events, cur = [], None
    for t in sorted(h_sec.keys() & p_sec.keys()):
        (alat, alon, aalt), (blat, blon, balt) = h_sec[t], p_sec[t]
        vert = abs(aalt - balt)
        lat_nm = enc.range_m(alat, alon, blat, blon) / enc.NM_M if vert < VERTICAL_FT else 99.0
        if lat_nm < LATERAL_NM and vert < VERTICAL_FT:
            if cur is not None and t - cur["end"] > 5:
                events.append(cur)
                cur = None
            if cur is None:
                cur = {"start": t, "end": t, "min": (lat_nm, vert, t)}
            cur["end"] = t
            if lat_nm < cur["min"][0]:
                cur["min"] = (lat_nm, vert, t)
    if cur is not None:
        events.append(cur)
    return events


def sources_near(points, t, span_s=30.0):
    return sorted({p["source"] for p in points if abs(p["t"] - t) <= span_s and p["source"]})


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--day", default="2025-01-01")
    ap.add_argument("--step", type=int, default=120, help="snapshot spacing in seconds (multiple of 5)")
    ap.add_argument("--workers", type=int, default=6)
    ap.add_argument("--out", default=os.path.join(enc.ROOT, "results", "dca_pairs.json"))
    args = ap.parse_args()

    sc = scan(args.day, args.step, args.workers)
    cats = {}
    for seen in sc["slots"].values():
        for a in seen or []:
            if a["hex"] and not a["hex"].startswith("~"):
                cats.setdefault(a["hex"].lower(), set()).add(a.get("category") or "")
    ops = dca_operations(args.day)
    candidates = sorted(set(cats) | ops)
    print("candidates: %d from scan, %d from KDCA operations, %d total" % (len(cats), len(ops), len(candidates)),
          file=sys.stderr)

    with cf.ThreadPoolExecutor(max_workers=args.workers) as ex:
        traces = dict(zip(candidates, ex.map(lambda i: enc.load_points(args.day, i), candidates)))
    helis, planes = {}, {}
    for icao, tr in traces.items():
        if tr is None:
            continue
        trc = {p["category"] for p in tr["points"] if p["category"]} | cats.get(icao, set())
        (helis if is_helicopter(tr["meta"], trc) else planes)[icao] = tr
    print("helicopters %d, airplanes %d" % (len(helis), len(planes)), file=sys.stderr)

    secs = {icao: per_second(tr["points"]) for icao, tr in list(helis.items()) + list(planes.items())}
    records = []
    for h_icao, h in sorted(helis.items()):
        for p_icao, p in sorted(planes.items()):
            for ev in find_events(secs[h_icao], secs[p_icao]):
                lat_nm, vert, t_min = ev["min"]
                hs, ps = sources_near(h["points"], t_min), sources_near(p["points"], t_min)
                cpa_utc = dt.datetime.fromtimestamp(t_min, dt.timezone.utc)
                a = enc.state_at(p["points"], t_min, 10.0)
                records.append({
                    "id": "dca-%s-%s-%s" % (cpa_utc.strftime("%H%M%S"), p_icao, h_icao),
                    "ownship": p_icao,
                    "intruder": h_icao,
                    "ownship_aircraft": p["meta"],
                    "intruder_aircraft": h["meta"],
                    "closest_approach": {
                        "utc": cpa_utc.isoformat(timespec="seconds"),
                        "unix": t_min,
                        "range_nm": round(lat_nm, 3),
                        "vertical_ft": round(vert),
                        "ownship_alt_ft": round(a["alt"]),
                        "ownship_from_dca_nm": round(dist_nm(a["lat"], a["lon"]), 2),
                    },
                    "inside_threshold_s": ev["end"] - ev["start"] + 1,
                    "sources_near_cpa": {p_icao: ps, h_icao: hs},
                    "both_broadcast_adsb": "adsb_icao" in hs and "adsb_icao" in ps,
                    "replay_window_unix": [t_min - WINDOW_BEFORE_S, t_min + WINDOW_AFTER_S],
                    "status": "replayable" if ("adsb_icao" in hs and "adsb_icao" in ps) else "not_visible_to_adsb_in",
                })
    records.sort(key=lambda r: r["closest_approach"]["unix"])
    ops = enc.read_operations(args.day)
    for r in records:  # field elevation for the height-above-ground estimate, as in ra_pairs
        op = enc.nearest_operation(ops, r["ownship"], r["closest_approach"]["unix"])
        if op is not None:
            op["aircraft"] = "ownship"
        r["nearest_operation"] = op
    doc = {
        "generated_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds"),
        "day": args.day,
        "command": "python3 eval/dca_pairs.py --day %s --step %d" % (args.day, args.step),
        "source": {
            "snapshots": "https://samples.adsbexchange.com/readsb-hist/%s/HHMMSSZ.json.gz" % args.day.replace("-", "/"),
            "operations": "https://samples.adsbexchange.com/operations-ax-v2/%s/operations.csv.gz" % args.day.replace("-", "/"),
            "traces": "https://samples.adsbexchange.com/traces/%s/<xx>/trace_full_<icao>.json" % args.day.replace("-", "/"),
            "terms": "ADS-B Exchange first-of-month sample, free for testing and evaluation; not redistributed here",
        },
        "criteria": {
            "reference": "NTSB AIR-25-01: lateral < 1 nm and vertical < 400 ft between commercial airplanes "
                         "and helicopters near DCA",
            "center": {"name": "KDCA", "lat": DCA[0], "lon": DCA[1]},
            "pair_radius_nm": PAIR_RADIUS_NM,
            "scan_radius_nm": SCAN_RADIUS_NM,
            "scan_ceiling_ft": SCAN_CEILING_FT,
            "scan_step_s": args.step,
            "airplane": "any non-helicopter with a trace (not limited to airline flights)",
        },
        "counts": {
            "candidates": len(candidates),
            "helicopters": len(helis),
            "airplanes": len(planes),
            "events": len(records),
            "both_broadcast_adsb": sum(r["both_broadcast_adsb"] for r in records),
        },
        "helicopters_seen": sorted(
            ({"icao": k, "type": v["meta"].get("t"), "operator": v["meta"].get("ownOp")} for k, v in helis.items()),
            key=lambda d: d["icao"]),
        "encounters": records,
    }
    with open(args.out, "w") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")
    print(json.dumps(doc["counts"], indent=1))


if __name__ == "__main__":
    main()
