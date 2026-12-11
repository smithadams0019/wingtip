"""The fault and latency legs of the Wingtip video, from the proof-run result files.

These two scenes show the lines the runs logged (results/wp5/faults/*/action.txt and the alert
logs; results/wp5/latency.txt), at an even reading pace: the runs were headless, so there is no
panel footage of them, and the scene title says the lines are shown as logged.
"""
import os
import re

from render_lib import ROOT, TEAL, TEXT, DIM, Pic, strip, still, sequence, term_frames

WP5 = os.path.join(ROOT, "results", "wp5")


def _alerts_ta(path):
    return [l.rstrip() for l in open(path) if l.startswith(("TA ", "CLR "))]


def leg_faults(J, segs, work, n):
    cells = [("LEG", str(n), 140, TEAL), ("SCENE", "BREAK IT MID-APPROACH", 640, TEXT),
             ("WE CHECK", "DOES THE TRAFFIC ALERT STILL COME ON TIME?", 720, TEXT),
             ("FOOTAGE", "LOGGED LINES", 240, DIM)]
    p = Pic(); strip(p, 470, cells); segs.append(still(p.save(J(f"strip{n}.png")), 2.8, J(f"s{n}a.mp4")))
    lines, notes, t = [], [], 0.0
    for d, say in (("kill-decode", "Decoder killed 10.6 s before the TA: SLM has a new one in 1.0 s."),
                   ("hang-decode", "Decoder frozen: HAM kills it at 2.85 s, SLM restarts it at 3.85 s."),
                   ("kill-panel", "Display killed while TRAFFIC shows: back in 1.0 s, TA back on glass.")):
        act = open(os.path.join(WP5, "faults", d, "action.txt")).read().splitlines()
        lines.append((t, "guest", "# " + act[0][2:].replace("      ", "   "))); t += 0.5
        lines.append((t, "guest", re.sub(r" signal_unix=\S+", "", act[1]))); t += 0.7
        notes.append((len(lines) - 1, say))
        alerts = [f for f in os.listdir(os.path.join(WP5, "faults", d)) if f.endswith(".alerts")][0]
        lines.append((t, "guest", "# grep -E '^(TA|CLR)' alerts.txt        (no fault: TA 205.590, CLR 245.600)")); t += 0.4
        for l in _alerts_ta(os.path.join(WP5, "faults", d, alerts)):
            lines.append((t, "guest", l)); t += 0.5
        t += 0.5
    notes.append((len(lines) - 1, "All three: the same TA, one chime, 0 missed deadlines."))
    fr = term_frames(lines, "DCA REPLAY AT 1X, SECURE IMAGE: FAULT SENT BY WT_FAULTWATCH (LINES AS LOGGED)", work,
                     "tf", cells, notes, tail_hold=3.0, max_gap=1.0)
    segs.append(sequence(fr, J(f"s{n}b.mp4")))


def leg_latency(J, segs, work, n):
    cells = [("LEG", str(n), 140, TEAL), ("SCENE", "RADIO TO ALARM", 480, TEXT),
             ("WE CHECK", "HOW LONG FROM A FRAME TO THE CHIME, AND UNDER A 10X FLOOD?", 880, TEXT),
             ("FOOTAGE", "TRACELOGGER", 240, DIM)]
    p = Pic(); strip(p, 470, cells); segs.append(still(p.save(J(f"strip{n}.png")), 2.8, J(f"s{n}a.mp4")))
    src = open(os.path.join(WP5, "latency.txt")).read().splitlines()
    i = next(k for k, l in enumerate(src) if l.strip().startswith("1x ("))
    body = [re.sub(r" {3,}", "   ", l.rstrip()) for l in src[i:i + 12]
            if l.strip() and ("->" in l or "p50" in l or l.strip().startswith("1x ("))]
    lines = [(0.0, "guest", "# python3 eval/wp5/latency.py ... results/wp5/latency/{1x,10x}/*.kev   (TraceEvent 100-106)")]
    t = 0.8
    for l in body:
        lines.append((t, "guest", l[:104])); t += 0.45
    k_tr = next(j for j, x in enumerate(lines) if "in the tracker" in x[2])
    k_ta = next(j for j, x in enumerate(lines) if "-> annunciator" in x[2] and "frame" in x[2])
    fr = term_frames(lines, "FRAME INTO /DEV/RF1090 TO EACH STAGE, MS (KVM GUEST)", work, "tl", cells,
                     [(k_tr, "A frame is in the tracker in 0.025 ms (p50); p99 0.14 ms."),
                      (k_ta, "Frame to chime: 34 ms p50. Under a 10x flood: p99 92 ms, 0 misses.")],
                     tail_hold=3.5, max_gap=1.0)
    segs.append(sequence(fr, J(f"s{n}b.mp4")))
