#!/usr/bin/env python3
"""compare_host.py - QNX alert scores against the host wt_sim scores of the same core, per encounter.

  python3 eval/wp5/compare_host.py --qnx results/ra_scores.json --host results/wp5/host-own-gap/ra_scores_combined.json \
      --rates results/wp5/replays/rates.txt --out results/wp5/qnx_vs_host_ra.json

For each encounter: TA time (start of the scored TA episode) and lead on QNX and on the host, the
difference, and the replay rate used on QNX. At n x the alerter's 100 ms wall-clock tick covers
n x 0.1 s of source time, so a difference up to about n x 0.1 s is the tick quantisation; anything
larger is listed under "unexplained" for a look.
"""
import argparse
import json
import sys


def load(p):
    with open(p) as f:
        d = json.load(f)
    return d, {e["id"]: e for e in d["encounters"]}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--qnx", required=True)
    ap.add_argument("--host", required=True)
    ap.add_argument("--rates", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    rates = {}
    with open(a.rates) as f:
        for line in f:
            p = line.split()
            if len(p) == 2:
                rates[p[0]] = float(p[1].rstrip("x"))
    qd, q = load(a.qnx)
    hd, h = load(a.host)
    rows, unexplained = [], []
    for i in sorted(h):
        he, qe = h[i], q.get(i)
        r = {"id": i, "rate_x": rates.get(i), "host_result": he.get("result"), "host_ta_src_s": he.get("ta_src_s"),
             "host_lead_s": he.get("lead_s")}
        if qe and qe.get("result") != "not_run":
            r.update({"qnx_result": qe.get("result"), "qnx_ta_src_s": qe.get("ta_src_s"), "qnx_lead_s": qe.get("lead_s")})
            if he.get("ta_src_s") is not None and qe.get("ta_src_s") is not None:
                d = round(qe["ta_src_s"] - he["ta_src_s"], 3)
                r["qnx_minus_host_s"] = d
                tol = 0.1 * (rates.get(i) or 1.0) + 0.05
                r["within_tick_quantisation"] = abs(d) <= tol
                if abs(d) > tol:
                    unexplained.append(i)
            elif qe.get("result") != he.get("result"):
                unexplained.append(i)
        rows.append(r)
    out = {"command": "python3 eval/wp5/compare_host.py " + " ".join(sys.argv[1:]),
           "qnx_summary": qd["summary"], "host_summary": hd["summary"],
           "unexplained": unexplained, "encounters": rows}
    with open(a.out, "w") as f:
        json.dump(out, f, indent=1)
    print("qnx ", qd["summary"])
    print("host", hd["summary"])
    for r in rows:
        print("%-28s %4sx host %-8s qnx %-8s diff %s" % (r["id"], r["rate_x"], r.get("host_ta_src_s"),
                                                       r.get("qnx_ta_src_s"), r.get("qnx_minus_host_s")))
    print("unexplained:", unexplained)


if __name__ == "__main__":
    main()
