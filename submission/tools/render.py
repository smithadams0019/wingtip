#!/usr/bin/env python3
"""Cut the silent Wingtip video from the real takes (see submission/shotlist.md).

  python3 submission/tools/render.py --take <dir with panel.mkv> --out submission/cut-silent.mp4
        [--score results/<ra_scores>.json --dca-score results/<dca_scores>.json --score-label "..."]

Inputs are only recorded footage and recorded lines:
  <take>/panel.mkv                  QEMU window of the guest (Screen output), x11grab, 30 fps
  submission/footage/dca-take1/     the take's log (TA time, wt_play counters, alert log)
  submission/footage/term/*.jsonl   serial and ssh lines with the host time they arrived
Cards, strips and notes are drawn here in the panel's stroke font (src/panel/pn_font.c).
Needs Pillow, numpy and ffmpeg (h264_nvenc if present, else libx264).
"""
import argparse
import json
import os
import re
import shutil
import statistics
import subprocess

from PIL import Image, ImageDraw

from render_lib import *  # noqa: F401,F403  (palette, Pic, strip, note, clips, terminal frames)
from render_legs import leg_faults, leg_latency
from render_lib import (SUB, ROOT, W, GLASS, GRID, TEXT, DIM, FAINT, AMBER, CYAN, TEAL, Pic, fit, strip,  # noqa: E402
                        note, still, sequence, panel_clip, term_frames, jsonl, run)


# ------------------------------------------------------------------------------ the cut
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--take", required=True)
    ap.add_argument("--out", default=os.path.join(SUB, "cut-silent.mp4"))
    ap.add_argument("--work", default=None)
    ap.add_argument("--score", default=os.path.join(ROOT, "results", "wp5", "ra_scores_with_1x_check.json"))
    ap.add_argument("--dca-score", default=os.path.join(ROOT, "results", "dca_scores.json"))
    ap.add_argument("--score-label", default="QNX 8.0 guest, secure image, a fresh stack per encounter, 15 replays at 1x and 18 at 4x")
    a = ap.parse_args()
    mkv = os.path.join(a.take, "panel.mkv")
    work = a.work or os.path.join(a.take, "render")
    if os.path.isdir(work):
        shutil.rmtree(work)
    os.makedirs(work)
    J = lambda n: os.path.join(work, n)  # noqa: E731
    segs = []
    term = os.path.join(SUB, "footage", "term")

    # 0 cold open: the TA appears (video 201.07 s = src 205.59 s)
    p = Pic(bg=None)
    note(p, "19:00:39Z, 1 Jan 2025. 2 nm south of Washington National.",
         sub="REAL RECORDED TRAFFIC, PLAYED INTO WINGTIP ON QNX 8.0")
    p.save(J("n-cold.png"))
    base = Pic().save(J("base-plain.png"))
    segs.append(panel_clip(mkv, 199.9, 205.9, 1.0, base, [(J("n-cold.png"), 0.0, 6.0)], J("s00.mp4")))

    # 1 stakes
    stakes = [
        ("29 JAN 2025", "67 KILLED IN THE COLLISION AT DCA.",
         "THE AIRLINER BROADCAST ADS-B OUT. IT COULD NOT RECEIVE ADS-B IN.",
         "NTSB FINAL REPORT AIR-26-02, 27 JAN 2026"),
        ("NTSB A-26-31", "ADS-B IN, A TRAFFIC DISPLAY,",
         "AND AN ALERT THE PILOT CAN HEAR.",
         "RECOMMENDATION TO THE FAA, 27 JAN 2026"),
        ("OCT 2021 - DEC 2024", "15,214 CLOSE CALLS AT DCA BETWEEN AIRLINERS AND HELICOPTERS.",
         "UNDER 1 NM APART AND UNDER 400 FT ABOVE OR BELOW.",
         "NTSB AIR-25-01, 11 MAR 2025"),
    ]
    for i, (k, l1, l2, src) in enumerate(stakes):
        p = Pic()
        p.text(k, 160, 380, 30, TEAL, 3.4)
        p.text(l1, 160, 500, fit(l1, 56, W - 320), TEXT, 6)
        p.text(l2, 160, 590, fit(l2, 40, W - 320), AMBER, 4.6)
        p.line([(160, 680), (560, 680)], GRID, 2)
        p.text("SOURCE: " + src, 160, 730, 18, DIM, 2.2)
        segs.append(still(p.save(J(f"stake{i}.png")), 3.8, J(f"s01{i}.mp4")))

    # 2 title
    p = Pic()
    logo = Image.open(os.path.join(ROOT, "brand", "logo-wide.png")).convert("RGBA")
    logo = logo.resize((3000, 1000), Image.LANCZOS)
    p.im.alpha_composite(logo, (420, 240))
    p.text("A TRAFFIC ALERT FOR AIRCRAFT THAT BROADCAST BUT CANNOT LISTEN", W / 2, 860, 24, DIM, 2.8, "c")
    segs.append(still(p.save(J("title.png")), 4.5, J("s02.mp4")))

    # 3 LEG 1 boot and policy
    cells1 = [("LEG", "1", 140, TEAL), ("SCENE", "POWER ON, POLICY FIRST", 720, TEXT),
              ("WE CHECK", "IS THE POLICY IN BEFORE ANYTHING RUNS?", 640, TEXT),
              ("FOOTAGE", "SERIAL CONSOLE + SSH", 240, DIM)]
    p = Pic(); strip(p, 470, cells1); segs.append(still(p.save(J("strip1.png")), 2.8, J("s03a.mp4")))
    host = jsonl(os.path.join(term, "boot-host.jsonl"))
    t_boot = host[0][0]
    boot = [x for x in jsonl(os.path.join(term, "boot.jsonl")) if x[0] >= t_boot and x[2].strip()]
    keep = re.compile(r"Loading security policy|Mounting|Startup complete|QNX localhost|wt-screen|"
                      r"Successfully switched|START\] Component 'slog2'")
    boot = sorted([host[0]] + [x for x in boot if keep.search(x[2])] + host[1:], key=lambda x: x[0])
    pol = [x for x in jsonl(os.path.join(term, "policy.jsonl")) if x[2].strip()]
    pol = [x for x in pol if "RECEIVE" not in x[2] and "REPLY" not in x[2] and "NANOSLEEP" not in x[2]]
    lines = boot + pol
    i_pol = len(boot)
    i_types = next(i for i, x in enumerate(lines) if x[2].startswith("# pidin -F"))
    fr = term_frames(lines, "SERIAL CONSOLE, THEN SSH ROOT@WINGTIP  (PAUSES OVER 1.2 S SHORTENED)", work, "t1",
                     [(c[0], c[1], c[2], c[3]) for c in cells1],
                     [(1, "Security policy loaded before any service starts."),
                      (i_pol + 2, "Policy immutable. Kernel priority cap: procnto -P 17."),
                      (i_types + 1, "Six processes, six uids, six secpol types.")], tail_hold=4.0)
    segs.append(sequence(fr, J("s03b.mp4")))

    # 4 LEG 2 the DCA minute
    cells2 = [("LEG", "2", 140, TEAL), ("SCENE", "THE DCA MINUTE, 19:00Z 1 JAN 2025", 760, TEXT),
              ("AIRCRAFT", "UNITED A320 LANDING DCA  /  MARYLAND STATE POLICE AW139", 840, TEXT)]
    p = Pic(); strip(p, 400, cells2)
    p.text("BOTH BROADCAST ADS-B. RECORDED BY ADS-B EXCHANGE RECEIVERS, RE-ENCODED AS DF17 FRAMES,",
           W / 2, 640, 20, DIM, 2.4, "c")
    p.text("PLAYED AT THEIR RECORDED TIMES INTO /DEV/RF1090 ON THE GUEST.", W / 2, 680, 20, DIM, 2.4, "c")
    segs.append(still(p.save(J("strip2.png")), 3.2, J("s04a.mp4")))
    # UTC track bar: t0_unix 1735757834 = 18:57:14Z = src 0; 300 s across 1440 px
    x_of = lambda src: 240 + src * 1440 / 300.0  # noqa: E731
    bar = Pic(bg=GLASS)
    bar.text("ONE ENCOUNTER, AS RECORDED", 240, 60, 18, DIM, 2.2)
    bar.text("PANEL: QEMU WINDOW OF THE GUEST (SCREEN OUTPUT), SECURE IMAGE", 1680, 60, 15, FAINT, 1.9, "r")
    bar.line([(240, 112), (1680, 112)], GRID, 3)
    for src, lab in [(46, "18:58Z"), (106, "18:59Z"), (166, "19:00Z"), (226, "19:01Z"), (286, "19:02Z")]:
        bar.line([(x_of(src), 104), (x_of(src), 120)], GRID, 2)
        bar.text(lab, x_of(src), 140, 13, FAINT, 1.6, "c")
    bar.line([(x_of(205.59), 96), (x_of(205.59), 128)], AMBER, 4)
    bar.text("TA ON", x_of(205.59) - 8, 92, 13, AMBER, 1.8, "r")
    bar.line([(x_of(240.0), 96), (x_of(240.0), 128)], CYAN, 4)
    bar.text("CLOSEST 0.35 NM", x_of(240.0) + 8, 92, 13, CYAN, 1.8)
    bar.save(J("base-dca.png"))
    mk = Image.new("RGBA", (16, 30), (0, 0, 0, 0))
    ImageDraw.Draw(mk).polygon([(0, 0), (16, 0), (8, 14)], fill=TEXT + (255,))
    ImageDraw.Draw(mk).rectangle([7, 12, 9, 30], fill=TEXT + (255,))
    mk.save(J("marker.png"))
    notes_a = []
    p = Pic(bg=None); note(p, "x8: the airliner on approach, the helicopter low by the river.", sub="FAST-FORWARD X8")
    notes_a.append((p.save(J("n-a1.png")), 0, 8.4))
    t0, t1 = 130.0, 196.5
    segs.append(panel_clip(mkv, t0, t1, 8.0, J("base-dca.png"), notes_a, J("s04b.mp4"),
                           bar=(J("marker.png"), f"{x_of(0)}-8+({t0}+t*8+{SRC_OFFSET})*1440/300")))
    t0, t1 = 196.5, 245.5
    nb = []
    for k, (s, a_, b_, sub) in enumerate([
            ("PROXIMATE: the helicopter ahead, under 900 ft below.", 0.4, 4.5, "REAL TIME FROM HERE"),
            ("TRAFFIC at 19:00:39Z: 34.4 s before the closest approach.", 4.6, 15.0, "ALERT LOG: TA 205.590 BY ZONE. THE ONLY TA OF THE ENCOUNTER"),
            ("The chime starts on the PC speaker, driven only by the annunciator.", 15.0, 25.0, "AURAL: TRAFFIC CHIME 1"),
            ("The callout tracks it: 12, then 1 o'clock, then passing behind.", 25.0, 37.0, "THE PANEL NOW SAYS BY TCAS: THE TAU TEST HAS TRIPPED TOO"),
            ("Closest approach 0.35 nm, 391 ft. The advisory is still up.", 37.0, 43.0, "19:01:14Z, FROM THE RECORDED TRACES"),
            ("It clears once the helicopter is behind. 0 deadlines missed.", 43.0, 49.0, "ALERT LOG: CLR 245.600. 50 MS DEADLINE EACH 100 MS TICK, WORST DECISION 0.8 MS")]):
        p = Pic(bg=None); note(p, s, sub=sub); nb.append((p.save(J(f"n-b{k}.png")), a_, b_))
    segs.append(panel_clip(mkv, t0, t1, 1.0, J("base-dca.png"), nb, J("s04c.mp4"),
                           bar=(J("marker.png"), f"{x_of(0)}-8+({t0}+t+{SRC_OFFSET})*1440/300")))

    leg_faults(J, segs, work, 3)
    leg_latency(J, segs, work, 4)

    # 5 LEG 5 sender checks
    cells3 = [("LEG", "5", 140, TEAL), ("SCENE", "WHO MAY TALK TO WHOM", 600, TEXT),
              ("WE CHECK", "CAN THE RADIO PARSER REACH THE ALARM?", 720, TEXT),
              ("FOOTAGE", "SSH ROOT@WINGTIP", 280, DIM)]
    p = Pic(); strip(p, 470, cells3); segs.append(still(p.save(J("strip3.png")), 2.8, J("s05a.mp4")))
    snd = [x for x in jsonl(os.path.join(term, "sender.jsonl")) if x[2].strip()]
    snd = [x for x in snd if "wt_stat" not in x[2] and not x[2].startswith("/dev/")]
    cmds = [i for i, x in enumerate(snd) if x[2].startswith("# ")]
    abl = os.path.join(ROOT, "results", "ablation", "sender-check")
    t = snd[-1][0] + 1.0
    for build, label in (("shipped", "SHIPPED ANNUNCIATOR"), ("ablated", "NEVER-SHIPPED: ANNUNCIATOR STARTED WITHOUT -A WT_ALERT_T")):
        snd.append((t, "host", f"host$ eval/ablate/ablate.sh sender-check   # {label}")); t += 0.8
        for l in open(os.path.join(abl, build + ".txt")).read().splitlines()[1:4]:
            snd.append((t, "guest", l.replace("$ ", "# ", 1) if l.startswith("$ ") else l)); t += 0.6
    i_abl = len(snd) - 2
    fr = term_frames(snd, "SSH ROOT@WINGTIP: WT_PROBE TRIES EACH PATH FROM THREE SECPOL TYPES", work, "t3",
                     cells3, [(cmds[0] + 2, "A root login cannot feed the tracker or set the alarm."),
                              (cmds[1] + 2, "The alert's type may set the alarm. It may not feed frames."),
                              (cmds[2] + 2, "The decoder's type may feed frames. It cannot open the alarm."),
                              (i_abl, "Take the annunciator's sender check out: the panel's type can silence it.")],
                     tail_hold=3.0, max_gap=1.0)
    segs.append(sequence(fr, J("s05b.mp4")))

    # 6b LEG 5 the same attack with the policy on and off
    cells5 = [("LEG", "6", 140, TEAL), ("SCENE", "THE SAME ATTACK, POLICY ON AND OFF", 760, TEXT),
              ("WE CHECK", "WHAT THE POLICY IS WORTH", 560, TEXT), ("FOOTAGE", "RECORDED LINES", 280, DIM)]
    p = Pic(); strip(p, 470, cells5); segs.append(still(p.save(J("strip5.png")), 2.8, J("s065a.mp4")))
    att = os.path.join(SUB, "footage")
    lines5 = []
    t = 0.0
    notes5 = []
    for img, label in (("attack-secure", "SECURE IMAGE"), ("attack-develop", "DEVELOP IMAGE (POLICY RECORDED, NOT ENFORCED)")):
        lines5.append((t, "host", f"host$ take_attack.sh dca-190114 195 30    # {label}")); t += 0.8
        pol = open(os.path.join(att, img, "policy.txt")).read().splitlines()
        lines5.append((t, "guest", "# secpol -Q")); t += 0.4
        lines5.append((t, "guest", pol[1])); t += 0.8
        lines5.append((t, "user", "# wt_spin -p 63 -n 2 -t 30      (at src 195 s)")); t += 0.6
        att_l = jsonl(os.path.join(att, img, "attack.jsonl"))
        t0a = att_l[0][0]
        start = next(float(l.split()[-1]) for l in open(os.path.join(att, img, "take.txt")) if l.startswith("# attack start"))
        base = t
        for (ta, _, txt) in att_l:
            t = base + min(ta - start, 2.0)
            lines5.append((t, "guest", txt))
        t += 1.0
        lines5.append((t, "guest", "# grep ^TA alerts.txt   (closest approach at src 240.0)")); t += 0.5
        for l in open(os.path.join(att, img, "alerts.txt")):
            if l.startswith("TA "):
                lines5.append((t, "guest", l.rstrip())); t += 0.5
        if img == "attack-develop":
            lines5.append((t, "guest", "# tail -2 slm.out")); t += 0.4
            for l in open(os.path.join(att, img, "slm-tail.txt")).read().splitlines()[-2:]:
                lines5.append((t, "guest", l)); t += 0.4
        notes5.append(len(lines5) - 1)
        t += 1.5
    i_sec = next(i for i, x in enumerate(lines5) if x[2].startswith("TA "))
    i_dev = len(lines5) - 3
    fr = term_frames(lines5, "THE SAME UID-1000 ATTACK DURING THE DCA APPROACH, TWO IMAGES (WAITS SHORTENED)", work, "t5",
                     cells5, [(i_sec, "Policy on: FIFO 63 refused. TRAFFIC at src 205.6: 34.4 s of warning."),
                              (i_dev - 2, "Policy off: granted. The alerter starved; TRAFFIC at 233.2: 6.8 s."),
                              (i_dev + 1, "HAM then killed the frozen alert and decode; SLM restarted them.")],
                     tail_hold=3.0, max_gap=1.0)
    segs.append(sequence(fr, J("s065b.mp4")))

    # 7 scorecard
    ra = json.load(open(a.score))
    dca = json.load(open(a.dca_score))
    sm = ra["summary"]
    leads = [e["lead_s"] for e in ra["encounters"] if e.get("lead_s") is not None and e["lead_s"] > 0]
    united = next(e for e in dca["encounters"] if e["id"].startswith("dca-190114"))
    p = Pic()
    p.text("DEBRIEF: 33 REAL ENCOUNTERS, 1 JAN 2025, BELOW 10,000 FT OVER THE US", 160, 190, 26, TEAL, 3.2)
    p.text("IN EACH, A CERTIFIED TCAS GAVE THE PILOTS A RESOLUTION ADVISORY. DID WINGTIP SPEAK FIRST?",
           160, 240, 18, DIM, 2.2)
    rows = [(f"{sm['ta_before_event']} OF {sm['encounters_scored']}", "TRAFFIC ADVISORY BEFORE THE REAL RESOLUTION ADVISORY"),
            (f"{statistics.median(leads):.1f} S", "MEDIAN WARNING BEFORE THE RA"),
            (f"{united['lead_s']:.1f} S", "BEFORE CLOSEST APPROACH IN THE DCA MINUTE YOU JUST SAW"),
            ("0", "ALERT DEADLINES MISSED IN 55,300 TICKS OVER ALL 35 QNX RUNS")]
    for i, (big, small) in enumerate(rows):
        y = 380 + i * 140
        p.text(big, 160, y, 64, AMBER if i < 3 else TEXT, 7)
        p.text(small, 640, y - 16, 24, TEXT, 2.8)
    p.text("SCORED BY EVAL/SCORE_RA.PY. SOURCE: " + a.score_label.upper(), 160, 960, 16, FAINT, 2.0)
    segs.append(still(p.save(J("score.png")), 7.0, J("s07.mp4")))

    lst = J("cut.txt")
    with open(lst, "w") as f:
        for s in segs:
            f.write(f"file '{s}'\n")
    run(["ffmpeg", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst, "-c", "copy", a.out])
    d = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", a.out],
                       capture_output=True, text=True).stdout.strip()
    print(f"wrote {a.out} ({float(d):.1f} s)")


if __name__ == "__main__":
    main()
