#!/usr/bin/env python3
"""Find the real TCAS resolution-advisory encounters in an ADS-B Exchange ACAS day file and
pair each with both aircraft's recorded traces.

  python3 eval/ra_pairs.py --day 2025-01-01            -> results/ra_pairs.json

An encounter is every RA report naming the same two aircraft (either one reporting), with
reports more than 300 s apart split into separate encounters. The aircraft whose TCAS issued
the first RA is the ownship. Selection, in order, each step recorded per encounter as `status`:

  no_threat_id      threat address 000000 (the RA did not name a threat)
  no_position       no position for the ownship in the RA reports or its trace
  outside_us        first RA outside the contiguous-US box (encounters.US_BOX)
  above_10000ft     ownship at or above 10,000 ft at the first RA
  -- the rows above are not counted as low-altitude US encounters --
  trace_missing     ADS-B Exchange has no trace for one of the two aircraft
  ownship_no_fix    the ownship trace has no point within 15 s of the RA
  ownship_ground    the ownship trace shows it on the ground at the RA (a parked aircraft)
  intruder_no_adsb  the intruder sent no ADS-B position within 30 s of the RA (it may have
                    been seen by multilateration only); an ADS-B In receiver cannot see it
  sparse_trace      fewer than 5 ADS-B points of either aircraft in the 120 s before the RA,
                    too few to build a track from
  replayable        both aircraft airborne and broadcasting ADS-B around the RA
"""
import argparse
import datetime as dt
import json
import os
import sys

import encounters as enc

WINDOW_BEFORE_S = 240.0
WINDOW_AFTER_S = 60.0
MIN_LEAD_IN_POINTS = 5


def classify(day, key, rows):
    a, b = key
    ras = [r for r in rows if r["advisory"].startswith("RA")] or rows
    first = ras[0]
    own, intruder = first["own"], first["threat"]
    t_ra = first["t"]
    rec = {
        "id": "ra-%s-%s-%s" % (dt.datetime.fromtimestamp(t_ra, dt.timezone.utc).strftime("%H%M%S"), own, intruder),
        "ownship": own,
        "intruder": intruder,
        "reported_by": sorted({r["own"] for r in rows}),
        "first_ra_utc": dt.datetime.fromtimestamp(t_ra, dt.timezone.utc).isoformat(timespec="milliseconds"),
        "first_ra_unix": round(t_ra, 3),
        "last_report_unix": round(rows[-1]["t"], 3),
        "first_advisory": first["advisory"],
        "advisories": sorted({r["advisory"] for r in rows}),
        "reports": len(rows),
    }
    if not enc.HEX6.match(intruder) or intruder == "000000":
        rec["status"] = "no_threat_id"
        return rec
    pos = next((r for r in rows if r["own"] == own and r["lat"] is not None), None)
    own_tr = enc.load_points(day, own)
    if pos is not None:
        lat, lon, alt = pos["lat"], pos["lon"], first["alt"] if first["alt"] is not None else pos["alt"]
    else:
        st = enc.state_at(own_tr["points"], t_ra, 30.0) if own_tr else None
        if not st or st.get("ground"):
            rec["status"] = "no_position"
            return rec
        lat, lon, alt = st["lat"], st["lon"], first["alt"]
    if alt is None and own_tr:
        st = enc.state_at(own_tr["points"], t_ra, 30.0)
        alt = st["alt"] if st and not st.get("ground") else None
    rec["ownship_at_ra"] = {"lat": round(lat, 5), "lon": round(lon, 5), "alt_ft": alt}
    if not enc.in_us_box(lat, lon):
        rec["status"] = "outside_us"
        return rec
    if alt is not None and alt >= 10000:
        rec["status"] = "above_10000ft"
        return rec
    rec["low_altitude_us"] = True

    int_tr = enc.load_points(day, intruder)
    if own_tr is None or int_tr is None:
        rec["status"] = "trace_missing"
        rec["missing"] = [x for x, t in ((own, own_tr), (intruder, int_tr)) if t is None]
        return rec
    rec["ownship_aircraft"] = own_tr["meta"]
    rec["intruder_aircraft"] = int_tr["meta"]
    so = enc.state_at(own_tr["points"], t_ra, 15.0)
    si = enc.state_at(int_tr["points"], t_ra, 30.0, adsb_only=True)
    if so and not so.get("ground") and si and not si.get("ground"):
        rec["at_first_ra"] = {
            "range_nm": round(enc.range_m(so["lat"], so["lon"], si["lat"], si["lon"]) / enc.NM_M, 3),
            "vertical_ft": round(abs(so["alt"] - si["alt"])),
            "intruder_alt_ft": round(si["alt"]),
        }
    ca = enc.closest_approach(own_tr["points"], int_tr["points"], t_ra - WINDOW_BEFORE_S, t_ra + WINDOW_AFTER_S)
    if ca:
        rec["closest_approach"] = {
            "unix": round(ca["t"], 1),
            "seconds_after_first_ra": round(ca["t"] - t_ra, 1),
            "range_nm": round(ca["range_m"] / enc.NM_M, 3),
            "vertical_ft": round(ca["vert_ft"]),
        }
    win = [t_ra - WINDOW_BEFORE_S, t_ra + WINDOW_AFTER_S]
    rec["replay_window_unix"] = [round(win[0], 3), round(win[1], 3)]
    near = lambda tr: [p for p in tr["points"] if win[0] <= p["t"] <= win[1]]  # noqa: E731
    o_pts, i_pts = near(own_tr), near(int_tr)
    rec["trace_points_in_window"] = {
        own: {"all": len(o_pts), "adsb": sum(p["source"] == "adsb_icao" for p in o_pts)},
        intruder: {"all": len(i_pts), "adsb": sum(p["source"] == "adsb_icao" for p in i_pts)},
    }
    rec["intruder_sources"] = sorted({p["source"] for p in i_pts if p["source"]})
    if so is None or so.get("ground"):
        rec["status"] = "ownship_ground" if so else "ownship_no_fix"
        return rec
    gs_near = [p["gs"] for p in o_pts if abs(p["t"] - t_ra) <= 15 and p["gs"] is not None]
    if gs_near and max(gs_near) < 30:
        rec["status"] = "ownship_ground"
        return rec
    if si is None or si.get("ground"):
        rec["status"] = "intruder_no_adsb"
        return rec
    lead_in = {
        k: sum(1 for p in pts if p["source"] == "adsb_icao" and t_ra - 120 <= p["t"] <= t_ra)
        for k, pts in ((own, o_pts), (intruder, i_pts))
    }
    rec["adsb_points_120s_before_ra"] = lead_in
    if min(lead_in.values()) < MIN_LEAD_IN_POINTS:
        rec["status"] = "sparse_trace"
        return rec
    rec["status"] = "replayable"
    return rec


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--day", default="2025-01-01")
    ap.add_argument("--out", default=os.path.join(enc.ROOT, "results", "ra_pairs.json"))
    args = ap.parse_args()

    rows = enc.read_acas(args.day)
    groups = enc.group_encounters(rows)
    directed = {(r["own"], r["threat"]) for r in rows}
    records = [classify(args.day, key, rs) for key, rs in groups]
    ops = enc.read_operations(args.day)
    for r in records:
        if r.get("low_altitude_us"):
            # field elevation for the height-above-ground estimate (TCAS uses a radio altimeter)
            # (ownship's own takeoff/landing first, else the intruder's)
            op = enc.nearest_operation(ops, r["ownship"], r["first_ra_unix"])
            if op is None:
                op = enc.nearest_operation(ops, r["intruder"], r["first_ra_unix"])
                if op is not None:
                    op["aircraft"] = "intruder"
            elif op is not None:
                op["aircraft"] = "ownship"
            r["nearest_operation"] = op

    counts = {}
    for r in records:
        counts[r["status"]] = counts.get(r["status"], 0) + 1
    low = [r for r in records if r.get("low_altitude_us")]
    doc = {
        "generated_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds"),
        "day": args.day,
        "command": "python3 eval/ra_pairs.py --day %s" % args.day,
        "source": {
            "acas": "https://samples.adsbexchange.com/acas/%s/acas.csv.gz" % args.day.replace("-", "/"),
            "traces": "https://samples.adsbexchange.com/traces/%s/<xx>/trace_full_<icao>.json" % args.day.replace("-", "/"),
            "terms": "ADS-B Exchange first-of-month sample, free for testing and evaluation; not redistributed here",
        },
        "selection": {
            "us_box": enc.US_BOX,
            "low_altitude": "ownship below 10,000 ft at the first RA",
            "encounter_split_gap_s": 300,
            "replay_window_s": [-WINDOW_BEFORE_S, WINDOW_AFTER_S],
            "min_adsb_points_120s_before_ra": MIN_LEAD_IN_POINTS,
        },
        "counts": {
            "ra_reports_naming_threat": len(rows),
            "directed_pairs": len(directed),
            "encounters": len(records),
            "low_altitude_us_encounters": len(low),
            "by_status": dict(sorted(counts.items())),
        },
        "encounters": records,
    }
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")
    print(json.dumps(doc["counts"], indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
