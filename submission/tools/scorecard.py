#!/usr/bin/env python3
"""Print the encounter scorecard (markdown) from a scored run.

  python3 submission/tools/scorecard.py <ra_scores.json> [--dca <dca_scores.json>]

Joins each scored encounter with results/ra_pairs.json (or dca_pairs.json) for the time,
the airport, the two aircraft and the advisory the real TCAS gave. Nothing is computed here
except sorting and the summary line; every number is read from the two files.
"""
import argparse
import json
import os
import statistics

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def load(p):
    with open(p, encoding="utf-8") as f:
        return json.load(f)


def kind(a):
    return (a or {}).get("t") or "?"


def rows(scores, pairs):
    meta = {e["id"]: e for e in pairs["encounters"]}
    out = []
    for s in scores["encounters"]:
        m = meta.get(s["id"], {})
        when = (m.get("first_ra_utc") or m.get("closest_approach", {}).get("utc") or "")[11:16]
        apt = (m.get("nearest_operation") or {}).get("airport", "")
        adv = (m.get("first_advisory") or "closest approach").replace("RA: ", "").capitalize()
        lead = s.get("lead_s")
        out.append((lead, when, apt, kind(m.get("ownship_aircraft")), kind(m.get("intruder_aircraft")),
                     adv, s["result"], s.get("first_ta_lead_s")))
    out.sort(key=lambda r: (r[0] is None, -(r[0] or 0)))
    return out


def table(rs, event_word):
    print(f"| UTC | Near | Own aircraft | Other aircraft | Real TCAS said | Wingtip TA, s before {event_word} |")
    print("|---|---|---|---|---|---|")
    for lead, when, apt, own, intr, adv, res, first in rs:
        if lead is None:
            cell = "no TA"
        elif lead < 0:
            cell = f"{abs(lead):.1f} s after"
        else:
            cell = f"{lead:.1f}"
            if first is not None and first != lead:
                cell += f" (first TA {first:.1f})"
        print(f"| {when} | {apt} | {own} | {intr} | {adv} | {cell} |")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("ra")
    ap.add_argument("--dca")
    a = ap.parse_args()
    ra = load(a.ra)
    rs = rows(ra, load(os.path.join(ROOT, "results", "ra_pairs.json")))
    leads = [r[0] for r in rs if r[0] is not None and r[0] > 0]
    sm = ra["summary"]
    print(f"Source: `{os.path.relpath(a.ra, ROOT)}` ({ra.get('alerts_from', '')})\n")
    print(f"{sm['ta_before_event']} of {sm['encounters_scored']} TA before the real RA; "
          f"median {statistics.median(leads):.1f} s, range {min(leads):.1f}-{max(leads):.1f} s; "
          f"{sm['ta_after_event']} after; {sm['no_ta']} without a TA.\n")
    table(rs, "the RA")
    if a.dca:
        print()
        table(rows(load(a.dca), load(os.path.join(ROOT, "results", "dca_pairs.json"))),
              "closest approach")


if __name__ == "__main__":
    main()
