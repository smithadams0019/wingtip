"""Shared helpers for the WP1 evaluation scripts: ACAS log parsing, trace handling, geometry.

Everything here is plain standard-library Python so the scripts run anywhere python3 does.
"""
import calendar
import time
import csv
import gzip
import math
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "data"))

import adsbx  # noqa: E402  (data/adsbx.py)

HEX6 = re.compile(r"^[0-9a-f]{6}$")
NM_M = 1852.0
EARTH_R_M = 6371008.8

# Contiguous-US box used to select encounters (degrees). It is a box, so it also takes in
# slivers of southern Canada and northern Mexico; each kept encounter is listed with its
# coordinates so anyone can check.
US_BOX = {"lat_min": 24.4, "lat_max": 49.4, "lon_min": -125.0, "lon_max": -66.9}


def day_epoch(day):
    y, m, d = (int(x) for x in day.split("-"))
    return calendar.timegm((y, m, d, 0, 0, 0))


def read_acas(day):
    """Rows of the day's ACAS file that name a threat aircraft (TIDh), as dicts."""
    base = day_epoch(day)
    out = []
    with gzip.open(adsbx.acas_path(day), "rt", newline="") as f:
        for row in csv.reader(f):
            if len(row) < 23:
                continue
            text = row[22].strip()
            if "TIDh:" not in text:
                continue
            threat = text.split("TIDh:", 1)[1].strip().lower()
            hh, mm, ss = row[1].strip().split(":")
            alt = row[9].strip()
            lat = row[7].strip()
            out.append({
                "t": base + int(hh) * 3600 + int(mm) * 60 + float(ss),
                "time": row[1].strip(),
                "own": row[2].strip().lower(),
                "threat": threat,
                "df": int(row[4]),
                "lat": float(lat) if lat else None,
                "lon": float(row[8]) if lat else None,
                "alt": int(alt) if alt else None,
                "advisory": text.split("TIDh:", 1)[0].strip().rstrip(";").strip(),
            })
    return out


def group_encounters(rows, split_gap_s=300.0):
    """Merge both-way reports of the same aircraft pair, split by gaps longer than split_gap_s."""
    by_pair = {}
    for r in rows:
        key = tuple(sorted((r["own"], r["threat"])))
        by_pair.setdefault(key, []).append(r)
    encounters = []
    for key, rs in by_pair.items():
        rs.sort(key=lambda r: r["t"])
        chunk = [rs[0]]
        for r in rs[1:]:
            if r["t"] - chunk[-1]["t"] > split_gap_s:
                encounters.append((key, chunk))
                chunk = []
            chunk.append(r)
        encounters.append((key, chunk))
    encounters.sort(key=lambda kc: kc[1][0]["t"])
    return encounters


def load_points(day, icao):
    """Trace points of one aircraft as dicts sorted by time, or None if there is no trace."""
    tr = adsbx.trace(day, icao)
    if tr is None:
        return None
    base = float(tr["timestamp"])
    pts = []
    callsign, category = None, None
    for p in tr["trace"]:
        det = p[8] if len(p) > 8 and isinstance(p[8], dict) else None
        if det:
            callsign = (det.get("flight") or "").strip() or callsign
            category = det.get("category") or category
        alt = p[3]
        pts.append({
            "t": base + float(p[0]),
            "lat": p[1],
            "lon": p[2],
            "alt": alt,  # int feet, "ground", or None
            "gs": p[4],
            "track": p[5],
            "vrate": p[7],
            "source": p[9] if len(p) > 9 else None,
            "callsign": callsign,
            "category": category,
        })
    pts.sort(key=lambda q: q["t"])
    meta = {k: tr.get(k) for k in ("icao", "r", "t", "desc", "ownOp")}
    return {"meta": meta, "points": pts}


def range_m(lat1, lon1, lat2, lon2):
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp, dl = p2 - p1, math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * EARTH_R_M * math.asin(min(1.0, math.sqrt(a)))


def state_at(points, t, max_gap_s=15.0, adsb_only=False):
    """Linearly interpolated airborne state at time t, or None when the trace has no airborne
    points within max_gap_s on each side (or the nearest point is on the ground)."""
    pts = [p for p in points if not adsb_only or p["source"] == "adsb_icao"]
    lo, hi = None, None
    for p in pts:
        if p["t"] <= t:
            lo = p
        else:
            hi = p
            break
    cands = [p for p in (lo, hi) if p is not None and abs(p["t"] - t) <= max_gap_s]
    if not cands:
        return None
    if any(not isinstance(p["alt"], (int, float)) for p in cands):
        return {"ground": True}
    if len(cands) == 1 or hi["t"] == lo["t"]:
        p = cands[0]
        return {"lat": p["lat"], "lon": p["lon"], "alt": p["alt"], "ground": False}
    w = (t - lo["t"]) / (hi["t"] - lo["t"])
    return {
        "lat": lo["lat"] + w * (hi["lat"] - lo["lat"]),
        "lon": lo["lon"] + w * (hi["lon"] - lo["lon"]),
        "alt": lo["alt"] + w * (hi["alt"] - lo["alt"]),
        "ground": False,
    }


def in_us_box(lat, lon):
    b = US_BOX
    return lat is not None and b["lat_min"] <= lat <= b["lat_max"] and b["lon_min"] <= lon <= b["lon_max"]


def closest_approach(a_pts, b_pts, t_from, t_to, step_s=1.0):
    """Smallest horizontal range (and the vertical gap at that moment) between two traces,
    sampled every step_s seconds where both are airborne. Returns None if never both airborne."""
    a_pts = [p for p in a_pts if t_from - 30 <= p["t"] <= t_to + 30]
    b_pts = [p for p in b_pts if t_from - 30 <= p["t"] <= t_to + 30]
    best = None
    t = t_from
    while t <= t_to:
        a, b = state_at(a_pts, t), state_at(b_pts, t)
        if a and b and not a["ground"] and not b["ground"]:
            r = range_m(a["lat"], a["lon"], b["lat"], b["lon"])
            if best is None or r < best["range_m"]:
                best = {"t": t, "range_m": r, "vert_ft": abs(a["alt"] - b["alt"])}
        t += step_s
    return best


def read_operations(day):
    """{icao: [(unix time, airport, operation, field elevation ft), ...]} from the day's
    takeoff/landing list."""
    ops = {}
    with gzip.open(adsbx.operations_path(day), "rt", newline="") as f:
        for row in csv.DictReader(f):
            try:
                t = calendar.timegm(time.strptime(row["time"], "%Y-%m-%d %H:%M:%S"))
                elev = int(float(row["elev"])) if row["elev"] else None
            except ValueError:
                continue
            ops.setdefault(row["icao"].lower(), []).append((t, row["airport"], row["operation"], elev))
    return ops


def nearest_operation(ops, icao, t, max_s=1800):
    """The ownship's takeoff or landing closest in time to t (within max_s), as a dict."""
    best = None
    for op_t, apt, kind, elev in ops.get(icao, []):
        if elev is not None and abs(op_t - t) <= max_s and (best is None or abs(op_t - t) < abs(best[0] - t)):
            best = (op_t, apt, kind, elev)
    if best is None:
        return None
    return {"airport": best[1], "operation": best[2], "unix": best[0], "seconds_from_event": round(best[0] - t),
            "field_elev_ft": best[3]}
