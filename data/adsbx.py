#!/usr/bin/env python3
"""Fetch ADS-B Exchange first-of-the-month sample files into data/raw/ (not committed).

Source: https://samples.adsbexchange.com/  (index page:
https://www.adsbexchange.com/products/historical-data/sample-data/). ADS-B Exchange offers the
data from the 1st of each month "free of charge" "for testing and evaluation". No open licence
is stated, so this repository ships this script and never the data. See data/SOURCES.md.

Usage:
  python3 data/adsbx.py acas   2025-01-01
  python3 data/adsbx.py trace  2025-01-01 a1270b a19b18
  python3 data/adsbx.py hist   2025-01-01 120000      (one 5-second snapshot, HHMMSS)
"""
import gzip
import json
import os
import sys
import time
import urllib.error
import urllib.request

BASE = "https://samples.adsbexchange.com"
HERE = os.path.dirname(os.path.abspath(__file__))
RAW = os.path.join(HERE, "raw", "adsbx")
AGENT = "wingtip-eval/1 (research replay)"


def _day_path(day):
    y, m, d = day.split("-")
    return f"{y}/{m}/{d}"


def _fetch(url, retries=4):
    """Body of url (still gzip-compressed if the server sent it so), or None on 404."""
    req = urllib.request.Request(url, headers={"User-Agent": AGENT, "Accept-Encoding": "gzip"})
    for attempt in range(retries):
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                return r.read()
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return None
            if attempt == retries - 1:
                raise
        except (urllib.error.URLError, TimeoutError):
            if attempt == retries - 1:
                raise
        time.sleep(1.5 * (attempt + 1))
    return None


def _get(url, dest):
    """Download url to dest once; return dest, or None if the server has no such file."""
    if os.path.exists(dest) and os.path.getsize(dest) > 0:
        return dest
    body = _fetch(url)
    if body is None:
        return None
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".part"
    with open(tmp, "wb") as f:
        f.write(body)
    os.replace(tmp, dest)
    return dest


def _read_json(path):
    with open(path, "rb") as f:
        head = f.read(2)
    opener = gzip.open if head == b"\x1f\x8b" else open
    with opener(path, "rt", encoding="utf-8") as f:
        return json.load(f)


def acas_path(day):
    """Path of the day's ACAS/TCAS RA file (gzip CSV), downloading it if needed."""
    url = f"{BASE}/acas/{_day_path(day)}/acas.csv.gz"
    dest = os.path.join(RAW, day, "acas.csv.gz")
    if _get(url, dest) is None:
        raise FileNotFoundError(url)
    return dest


def trace(day, icao):
    """The aircraft's full-day trace as a dict, or None if ADS-B Exchange has none."""
    icao = icao.lower()
    url = f"{BASE}/traces/{_day_path(day)}/{icao[-2:]}/trace_full_{icao}.json"
    dest = os.path.join(RAW, day, "traces", f"trace_full_{icao}.json")
    return None if _get(url, dest) is None else _read_json(dest)


def hist(day, hhmmss):
    """One readsb-hist snapshot (every aircraft seen in that 5-second slot) as a dict, or None."""
    url = f"{BASE}/readsb-hist/{_day_path(day)}/{hhmmss}Z.json.gz"
    dest = os.path.join(RAW, day, "hist", f"{hhmmss}Z.json.gz")
    return None if _get(url, dest) is None else _read_json(dest)


def hist_nocache(day, hhmmss):
    """Like hist(), but kept in memory only (for scans over many snapshots)."""
    body = _fetch(f"{BASE}/readsb-hist/{_day_path(day)}/{hhmmss}Z.json.gz")
    if body is None:
        return None
    if body[:2] == b"\x1f\x8b":
        body = gzip.decompress(body)
    return json.loads(body)


def operations_path(day):
    """Path of the day's takeoff/landing list (gzip CSV), downloading it if needed."""
    url = f"{BASE}/operations-ax-v2/{_day_path(day)}/operations.csv.gz"
    dest = os.path.join(RAW, day, "operations.csv.gz")
    if _get(url, dest) is None:
        raise FileNotFoundError(url)
    return dest


def main(argv):
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    what, day = argv[1], argv[2]
    if what == "acas":
        print(acas_path(day))
    elif what == "trace":
        for icao in argv[3:]:
            t = trace(day, icao)
            print(icao, "missing" if t is None else f"{len(t['trace'])} points")
    elif what == "hist":
        for slot in argv[3:]:
            h = hist(day, slot)
            print(slot, "missing" if h is None else f"{len(h['aircraft'])} aircraft")
    else:
        print(__doc__, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
