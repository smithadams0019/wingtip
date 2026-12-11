#!/usr/bin/env python3
"""Score traffic advisories against the real TCAS resolution advisories.

For every replayable encounter in results/ra_pairs.json, read the alert log written while its
replay ran (docs/replay-format.md, "Alert log") and measure

  lead_s = (time of the real RA) - (start of the last TA for that intruder that began at or
           before the RA)

in replay source time. Positive means the traffic advisory came first.

  python3 eval/score_ra.py --alerts runs/qnx-2026-12-12 --label "Wingtip on QNX 8.0 (QEMU x86_64)"
      -> results/ra_scores.json
  python3 eval/score_ra.py --pairs results/dca_pairs.json --alerts ...   -> results/dca_scores.json
      (no RA there: the event to beat is the closest approach)

  python3 eval/score_ra.py --reference
      -> writes host reference alert logs to data/raw/alerts-reference/ and scores them into
         results/ra_scores_reference.json. The reference is a few lines of Python applying the
         published TCAS II v7.1 TA thresholds (FAA, "Introduction to TCAS II Version 7.1",
         Table 2) to the replay points. It exists to cross-check Wingtip's C alerter; it is not
         Wingtip and its numbers are never reported as Wingtip's.
"""
import argparse
import datetime as dt
import json
import math
import os
import statistics
import sys

import encounters as enc

REPLAY_DIR = os.path.join(enc.ROOT, "data", "raw", "replay")

# (upper altitude bound ft, sensitivity level, TA tau s, TA DMOD nmi, TA ZTHR ft)
TA_TABLE = [
    (1000, 2, 20, 0.30, 850),
    (2350, 3, 25, 0.33, 850),
    (5000, 4, 30, 0.48, 850),
    (10000, 5, 40, 0.75, 850),
    (20000, 6, 45, 1.00, 850),
    (42000, 7, 48, 1.30, 850),
    (1e9, 7, 48, 1.30, 1200),
]


def read_replay_header(path):
    meta = {}
    with open(path) as f:
        for line in f:
            if not line.startswith("#"):
                break
            parts = line[1:].split()
            if len(parts) >= 2:
                meta[parts[0]] = parts[1]
    return meta


def parse_alert_log(path):
    """List of (kind, src_s, ownship, intruder, fields...) from an alert log."""
    out = []
    with open(path) as f:
        for line in f:
            p = line.split()
            if len(p) >= 4 and p[0] in ("TA", "CLR"):
                try:
                    out.append((p[0], float(p[1]), p[2].lower(), p[3].lower(), p[4:]))
                except ValueError:
                    continue
    return out


# ---------------------------------------------------------------- reference alerter (host)

def _points(csv_path):
    tracks = {}
    with open(csv_path) as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            t, icao, lat, lon, alt, gs, trk, vr, _cs, _cat = line.rstrip("\n").split(",")
            if alt == "ground":
                tracks.setdefault(icao, []).append({"t": float(t), "ground": True})
                continue
            prev = next((q for q in reversed(tracks.get(icao, [])) if not q["ground"]), None)
            # a receiver keeps the last velocity it decoded until a new one arrives
            tracks.setdefault(icao, []).append({
                "t": float(t), "ground": False, "lat": float(lat), "lon": float(lon), "alt": float(alt),
                "gs": float(gs) if gs else (prev["gs"] if prev else None),
                "trk": float(trk) if trk else (prev["trk"] if prev else None),
                "vr": float(vr) if vr else (prev["vr"] if prev else 0.0),
            })
    return tracks


def _latest(track, t, max_age_s=10.0):
    last = None
    for p in track:
        if p["t"] > t:
            break
        last = p
    if last is None or last["ground"] or t - last["t"] > max_age_s or last["gs"] is None or last["trk"] is None:
        return None
    return last


def _enu(p, t, lat0, lon0):
    """Dead-reckon p to time t; return position (m east, m north, ft up) and velocity (m/s, ft/s)."""
    dt_s = t - p["t"]
    ve = p["gs"] * 0.514444 * math.sin(math.radians(p["trk"]))
    vn = p["gs"] * 0.514444 * math.cos(math.radians(p["trk"]))
    x = math.radians(p["lon"] - lon0) * enc.EARTH_R_M * math.cos(math.radians(lat0)) + ve * dt_s
    y = math.radians(p["lat"] - lat0) * enc.EARTH_R_M + vn * dt_s
    z = p["alt"] + p["vr"] / 60.0 * dt_s
    return (x, y, z), (ve, vn, p["vr"] / 60.0)


def ta_test(own, other, t, elev_ft=0.0):
    """TCAS II v7.1 style TA test; returns (is_ta, range_nm, rel_alt_ft, tau_s). The sensitivity
    level comes from height above the field (pressure altitude - elev_ft), standing in for the
    radio altitude TCAS uses."""
    (ox, oy, oz), (ove, ovn, ovz) = _enu(own, t, own["lat"], own["lon"])
    (ix, iy, iz), (ive, ivn, ivz) = _enu(other, t, own["lat"], own["lon"])
    rx, ry, rz = ix - ox, iy - oy, iz - oz
    vx, vy, vz = ive - ove, ivn - ovn, ivz - ovz
    r = math.hypot(rx, ry) / enc.NM_M
    rdot = (rx * vx + ry * vy) / max(math.hypot(rx, ry), 1e-6) / enc.NM_M  # nmi/s
    _, _, tau_thr, dmod, zthr = next(row for row in TA_TABLE if oz - elev_ft < row[0])
    if r <= dmod:
        range_ok, tau = True, 0.0
    elif rdot < 0:
        tau = -(r * r - dmod * dmod) / (r * rdot)
        range_ok = tau <= tau_thr
    else:
        range_ok, tau = False, float("inf")
    if abs(rz) <= zthr:
        vert_ok = True
    elif rz * vz < 0:
        vert_ok = -rz / vz <= tau_thr
    else:
        vert_ok = False
    return range_ok and vert_ok, r, rz, tau


def reference_log(csv_path, ownship, elev_ft=0.0, step_s=0.5):
    tracks = _points(csv_path)
    own_tr = tracks.get(ownship, [])
    lines, active = [], {}
    t_end = max(p["t"] for tr in tracks.values() for p in tr)
    t = 0.0
    while t <= t_end:
        own = _latest(own_tr, t)
        for icao, tr in tracks.items():
            if icao == ownship:
                continue
            other = _latest(tr, t)
            is_ta = False
            if own and other:
                is_ta, r, rz, tau = ta_test(own, other, t, elev_ft)
            if is_ta and not active.get(icao):
                lines.append("TA %.1f %s %s %.3f %+d %.1f" % (t, ownship, icao, r, round(rz), min(tau, 999.0)))
            elif not is_ta and active.get(icao):
                lines.append("CLR %.1f %s %s" % (t, ownship, icao))
            active[icao] = is_ta
        t += step_s
    return lines


# ---------------------------------------------------------------- scoring

def score(pairs, alert_dir, replay_dir):
    rows = []
    for rec in pairs["encounters"]:
        if rec.get("status") != "replayable":
            continue
        meta = read_replay_header(os.path.join(replay_dir, rec["id"] + ".avr"))
        # the event to beat: the real RA when there was one, else the closest approach
        event = "ra" if "ra_unix" in meta else "cpa"
        t_ra = float(meta[event + "_unix"]) - float(meta["t0_unix"])
        row = {"id": rec["id"], "ownship": rec["ownship"], "intruder": rec["intruder"],
               "event": event, "event_src_s": round(t_ra, 1)}
        log = os.path.join(alert_dir, rec["id"] + ".alerts")
        if not os.path.exists(log):
            row["result"] = "not_run"
            rows.append(row)
            continue
        events = [a for a in parse_alert_log(log) if a[3] == rec["intruder"]]
        tas = [a for a in events if a[0] == "TA"]
        if not tas:
            row["result"] = "no_ta"
        else:
            before = [a for a in tas if a[1] <= t_ra]
            # the TA episode that began last at or before the event: the warning the crew had
            # going into it (a TA that came and cleared minutes earlier does not count)
            ref = before[-1] if before else tas[0]
            row["ta_src_s"] = round(ref[1], 1)
            row["lead_s"] = round(t_ra - ref[1], 1)
            row["first_ta_lead_s"] = round(t_ra - tas[0][1], 1)
            row["result"] = "ta_before_event" if before else "ta_after_event"
            state = None
            for kind, ts, *_ in events:
                if ts <= t_ra:
                    state = kind
            row["ta_showing_at_event"] = state == "TA"
            if ref[4]:
                row["ta_fields"] = ref[4]
        ca = rec.get("closest_approach")
        if ca:
            row["closest_approach_nm"] = ca["range_nm"]
            row["closest_approach_vertical_ft"] = ca["vertical_ft"]
        rows.append(row)
    leads = [r["lead_s"] for r in rows if r["result"] == "ta_before_event"]
    ran = [r for r in rows if r["result"] != "not_run"]
    summary = {
        "encounters_scored": len(ran),
        "not_run": len(rows) - len(ran),
        "ta_before_event": len(leads),
        "ta_after_event": sum(r["result"] == "ta_after_event" for r in rows),
        "no_ta": sum(r["result"] == "no_ta" for r in rows),
    }
    if leads:
        summary.update({
            "lead_s_median": round(statistics.median(leads), 1),
            "lead_s_min": min(leads),
            "lead_s_max": max(leads),
        })
    return summary, rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--pairs", default=os.path.join(enc.ROOT, "results", "ra_pairs.json"))
    ap.add_argument("--replays", default=REPLAY_DIR)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--alerts", help="directory of <encounter id>.alerts logs from a Wingtip run")
    g.add_argument("--reference", action="store_true", help="score the host reference alerter")
    ap.add_argument("--label", default="", help="what produced the alert logs (written to the result)")
    ap.add_argument("--out")
    args = ap.parse_args()

    with open(args.pairs) as f:
        pairs = json.load(f)
    stem = os.path.basename(args.pairs).split("_pairs")[0]  # "ra" or "dca"
    if args.reference:
        alert_dir = os.path.join(enc.ROOT, "data", "raw", "alerts-reference")
        os.makedirs(alert_dir, exist_ok=True)
        for rec in pairs["encounters"]:
            if rec.get("status") == "replayable":
                meta = read_replay_header(os.path.join(args.replays, rec["id"] + ".avr"))
                lines = reference_log(os.path.join(args.replays, rec["id"] + ".points.csv"), rec["ownship"],
                                      float(meta.get("elev_ft", 0)))
                with open(os.path.join(alert_dir, rec["id"] + ".alerts"), "w") as f:
                    f.write("\n".join(lines) + ("\n" if lines else ""))
        label = "host Python reference of the published TCAS II v7.1 TA thresholds (not Wingtip)"
        out = args.out or os.path.join(enc.ROOT, "results", stem + "_scores_reference.json")
        cmd = "python3 eval/score_ra.py --pairs %s --reference" % os.path.relpath(args.pairs, enc.ROOT)
    else:
        alert_dir = args.alerts
        label = args.label or alert_dir
        out = args.out or os.path.join(enc.ROOT, "results", stem + "_scores.json")
        cmd = "python3 eval/score_ra.py --pairs %s --alerts %s --label %r" % (
            os.path.relpath(args.pairs, enc.ROOT), args.alerts, args.label)
    summary, rows = score(pairs, alert_dir, args.replays)
    doc = {
        "generated_utc": dt.datetime.now(dt.timezone.utc).isoformat(timespec="seconds"),
        "command": cmd,
        "alerts_from": label,
        "definition": "lead_s = event time - start of the last TA naming the same intruder that began at or "
                      "before the event, in replay source time (s); first_ta_lead_s uses the first TA "
                      "instead; event = the real TCAS RA (ra_pairs) or the closest approach (dca_pairs); "
                      "positive = TA first",
        "altitude_note": "sensitivity level chosen from pressure altitude minus the field elevation "
                         "in the replay header (elev_ft); real TCAS uses a radio altimeter, which the "
                         "recording does not carry",
        "summary": summary,
        "encounters": rows,
    }
    with open(out, "w") as f:
        json.dump(doc, f, indent=1)
        f.write("\n")
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
