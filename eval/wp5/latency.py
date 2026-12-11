#!/usr/bin/env python3
"""latency.py - frame-to-alert latency from a QNX tracelogger capture of the Wingtip stack.

Reads `traceprinter -f <file.kev>` text (or the .kev itself, running traceprinter) and pairs
the Wingtip user events (docs/core-interfaces.md, "TraceEvent markers"):

  100 RF_IN       rf1090 accepted frame <seq>
  101 DECODED     decode sent frame <seq> to the tracker
  102 TRACKED     track applied a batch ending at frame <seq>
  103 TICK        alert's 100 ms timer pulse arrived (tick number)
  104 DECIDED     alert finished that tick's decision
  105 TA_ON       alert raised a TA caused by frame <seq>
  106 ANNUNCIATED annunciator accepted the TA for frame <seq>

Per frame:  in->decoded (101-100), in->tracked (102-100), in->decision (the 104 of the first tick that starts
after the frame was tracked, minus 100): how long a frame that came off the air waits before the
alerter has judged it. Per TA: in->TA_ON (105-100) and in->annunciated (106-100), the time from
the frame entering /dev/rf1090 to the TA reaching the annunciator.

  python3 eval/wp5/latency.py --label "1x ra-023855" --out results/wp5/latency-1x.json run.kev [...]
Several files are pooled (each is paired on its own: sequence numbers restart per stack).
Times come from the guest's ClockCycles (TSC) in a KVM guest: they are KVM-guest numbers.
"""
import argparse
import json
import os
import re
import shutil
import statistics
import subprocess
import sys

EV = re.compile(r"^t:0x([0-9a-f]+) CPU:(\d+) USREVENT\s*:EVENT:(\d+)\s.*?d0:0x([0-9a-f]+) d1:0x([0-9a-f]+)")
CPS = re.compile(r"TRACE_CYCLES_PER_SEC::\s*(\d+)")


def read_text(path):
    if path.endswith(".kev"):
        tp = shutil.which("traceprinter")
        if not tp:
            sys.exit("traceprinter not on PATH (source ~/qnx800/qnxsdp-env.sh)")
        return subprocess.run([tp, "-f", path], capture_output=True, text=True, check=True).stdout
    with open(path) as f:
        return f.read()


def parse(text):
    cps = None
    evs = []
    for line in text.splitlines():
        if cps is None:
            m = CPS.search(line)
            if m:
                cps = int(m.group(1))
                continue
        m = EV.match(line)
        if m:
            code = int(m.group(3))
            if 100 <= code <= 106:
                evs.append((int(m.group(1), 16), code, int(m.group(4), 16), int(m.group(5), 16)))
    if not cps:
        sys.exit("no TRACE_CYCLES_PER_SEC in the trace header")
    evs.sort(key=lambda e: e[0])
    return cps, evs


def pair(cps, evs):
    ms = lambda c: c * 1000.0 / cps
    t_in, t_dec, t_trk = {}, {}, {}
    decisions, ticks, done = [], [], {}
    tas, anns = [], {}
    last_tracked = 0
    for t, code, d0, d1 in evs:
        if code == 100:
            t_in.setdefault(d0, t)
        elif code == 101:
            t_dec.setdefault(d0, t)
        elif code == 102:
            # the batch covers every frame after the previous batch up to d0
            for s in range(last_tracked + 1, d0 + 1):
                if s in t_in and s not in t_trk:
                    t_trk[s] = t
            last_tracked = max(last_tracked, d0)
        elif code == 103:
            ticks.append((t, d0))
        elif code == 104:
            done.setdefault(d0, t)
            decisions.append(t)
        elif code == 105:
            tas.append((t, d0, d1))
        elif code == 106:
            anns.setdefault(d0, t)
    # the first alert tick that STARTS after the frame was tracked takes the snapshot that
    # contains it; its 104 (same tick number) is when the frame has been judged
    import bisect
    tick_t = [x[0] for x in ticks]
    in_dec, in_trk, in_decide = [], [], []
    for s, t0 in t_in.items():
        if s in t_dec:
            in_dec.append(ms(t_dec[s] - t0))
        if s in t_trk:
            in_trk.append(ms(t_trk[s] - t0))
            i = bisect.bisect_left(tick_t, t_trk[s])
            if i < len(ticks) and ticks[i][1] in done:
                in_decide.append(ms(done[ticks[i][1]] - t0))
    ta_rows = []
    for t, seq, icao in tas:
        row = {"seq": seq, "intruder": "%06x" % icao}
        k = bisect.bisect_right(tick_t, t) - 1  # the tick whose decision raised the TA
        if k >= 0 and seq in anns:
            row["tick_to_annunciated_ms"] = round(ms(anns[seq] - ticks[k][0]), 3)
        if seq in t_in:
            row["in_to_ta_on_ms"] = round(ms(t - t_in[seq]), 3)
            if seq in anns:
                row["in_to_annunciated_ms"] = round(ms(anns[seq] - t_in[seq]), 3)
            # frame-triggered: raised by the first tick after that frame was tracked; otherwise
            # the TA came from a later tick projecting the tracks forward (no new frame needed)
            first = bisect.bisect_left(tick_t, t_trk.get(seq, t))
            row["trigger"] = "frame" if k == first else "projection"
        ta_rows.append(row)
    return {"frames_in": len(t_in), "in_to_decoded": in_dec, "in_to_tracked": in_trk,
            "in_to_decision": in_decide, "ta": ta_rows, "decisions": len(decisions)}


def stats(xs):
    if not xs:
        return None
    s = sorted(xs)
    q = lambda p: s[min(len(s) - 1, max(0, int(round(p * (len(s) - 1)))))]
    return {"n": len(s), "p50_ms": round(statistics.median(s), 3), "p99_ms": round(q(0.99), 3),
            "max_ms": round(s[-1], 3), "min_ms": round(s[0], 3)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--label", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("traces", nargs="+")
    a = ap.parse_args()
    pooled = {"in_to_decoded": [], "in_to_tracked": [], "in_to_decision": []}
    tas, per_file = [], []
    for p in a.traces:
        cps, evs = parse(read_text(p))
        r = pair(cps, evs)
        for k in pooled:
            pooled[k] += r[k]
        for row in r["ta"]:
            row["trace"] = os.path.basename(p)
        tas += r["ta"]
        per_file.append({"trace": os.path.basename(p), "frames_in": r["frames_in"],
                         "decisions": r["decisions"], "tas": len(r["ta"]),
                         "in_to_decision": stats(r["in_to_decision"])})
    out = {
        "label": a.label,
        "command": "python3 eval/wp5/latency.py " + " ".join(sys.argv[1:]),
        "clock": "guest ClockCycles (TSC) inside a KVM guest, 2 vCPUs: KVM-guest numbers, not bare metal",
        "definitions": {
            "in_to_decoded": "TraceEvent 101 - 100 for the same frame sequence",
            "in_to_tracked": "102 (batch containing the frame) - 100",
            "in_to_decision": "104 of the first alert tick (103) that starts after the frame was tracked - 100; "
                              "includes the wait for the next 100 ms alert tick (mean ~50 ms by design)",
            "frame_triggered_in_to_annunciated": "106 - 100 for a TA raised by the first alert tick after its frame "
                                                 "was tracked: frame entering /dev/rf1090 to the TA at the annunciator",
            "all_tas_tick_to_annunciated": "106 - 103 of the tick that raised the TA (every TA, including those raised "
                                           "by projecting tracks between frames, where no single frame is the cause)",
            "panel": "the panel polls the alerter every 100 ms (docs/panel.md), so a TA reaches the glass within one "
                     "panel period plus its draw (WP4: mean 2.8-3.3 ms) after it is decided; no trace marker in the panel",
        },
        "summary": {k: stats(v) for k, v in pooled.items()},
        "ta_summary": {
            "frame_triggered_in_to_annunciated": stats([r["in_to_annunciated_ms"] for r in tas
                                                        if r.get("trigger") == "frame" and "in_to_annunciated_ms" in r]),
            "all_tas_tick_to_annunciated": stats([r["tick_to_annunciated_ms"] for r in tas if "tick_to_annunciated_ms" in r]),
            "tas_frame_triggered": sum(1 for r in tas if r.get("trigger") == "frame"),
            "tas_projection_triggered": sum(1 for r in tas if r.get("trigger") == "projection"),
        },
        "tas": tas,
        "per_trace": per_file,
    }
    with open(a.out, "w") as f:
        json.dump(out, f, indent=1)
    json.dump({"summary": out["summary"], "ta_summary": out["ta_summary"]}, sys.stdout, indent=1)
    print()


if __name__ == "__main__":
    main()
