#!/usr/bin/env python3
"""Gallery images and the Devpost thumbnail, from the real takes only.

  python3 submission/tools/gallery.py --take <dir with panel.mkv and render/>

Run render.py first: the terminal pictures are its last frame of each terminal scene. Each
gallery image is the real frame on night glass with a flight strip under it saying what it
shows. Writes submission/gallery/1-*.png ... and thumbnail.png (1500x1000).
"""
import argparse
import glob
import os
import subprocess

from PIL import Image

import render as R

OUT = os.path.join(R.SUB, "gallery")


def panel_frame(mkv, t, path):
    subprocess.run(["ffmpeg", "-loglevel", "error", "-y", "-ss", f"{t}", "-i", mkv, "-frames:v", "1",
                    "-vf", R.PANEL_CROP, path], check=True)
    return Image.open(path).convert("RGBA")


def mount(img, cells, path, note_text):
    p = R.Pic()
    im = img.resize((1600, int(img.height * 1600 / img.width)), Image.LANCZOS)
    if im.height > 760:
        im = img.resize((int(img.width * 760 / img.height), 760), Image.LANCZOS)
    k = R.Pic.SS
    big = im.resize((im.width * k, im.height * k), Image.LANCZOS)
    x = (R.W - im.width) // 2
    p.im.alpha_composite(big, (x * k, 40 * k))
    p.rect(x - 2, 38, im.width + 4, im.height + 4, outline=R.RULE, width=2)
    R.strip(p, 830, cells, h=104)
    p.text(note_text, R.W / 2, 1010, 22, R.AMBER, 2.8, "c")
    return p.save(path)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--take", required=True)
    a = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)
    mkv = os.path.join(a.take, "panel.mkv")
    work = os.path.join(a.take, "render")
    tmp = os.path.join(work, "g.png")
    v = lambda src: src - R.SRC_OFFSET  # noqa: E731  video time of a source time

    shots = [
        ("1-traffic.png", panel_frame(mkv, v(205.59) + 0.6, tmp),
         [("SRC", "205.6 S", 200, R.TEAL), ("PANEL", "TRAFFIC  12 O'CLOCK LOW 2.0 NM", 800, R.TEXT),
          ("ENCOUNTER", "UNITED A320 / MSP AW139, DCA, 1 JAN 2025", 700, R.DIM)],
         "TRAFFIC 34.4 S BEFORE THE CLOSEST APPROACH (0.35 NM, 391 FT). SECURE QNX GUEST."),
        ("x-proximate.png", panel_frame(mkv, v(203.0), tmp),
         [("SRC", "201.4 S", 200, R.TEAL), ("PANEL", "PROXIMATE TRAFFIC, 800 FT BELOW", 800, R.TEXT),
          ("NEXT", "TRAFFIC AT 205.6 S", 700, R.DIM)],
         "BEFORE THE ADVISORY: THE HELICOPTER IS ON THE PLOT AS PROXIMATE TRAFFIC."),
        ("x-by-tcas.png", panel_frame(mkv, v(221.5), tmp),
         [("SRC", "221.0 S", 200, R.TEAL), ("PANEL", "1 O'CLOCK LOW, BY TCAS", 800, R.TEXT),
          ("WHY", "TAU UNDER THE TCAS II V7.1 TABLE", 700, R.DIM)],
         "AS THE RANGE CLOSES THE TCAS THRESHOLD TEST TRIPS TOO, AND THE PANEL SAYS SO."),
    ]
    cap = os.path.join(R.ROOT, "results", "panel", "secure-dca-190114", "panel-03-ta-src221.0.png")
    if os.path.exists(cap):
        shots.append(("2-guest-capture.png", Image.open(cap).convert("RGBA"),
                      [("SOURCE", "SCREEN_READ_WINDOW", 420, R.TEAL), ("TAKEN BY", "THE PANEL ITSELF, ON THE GUEST", 760, R.TEXT),
                       ("IMAGE", "SECURE POLICY, UID 2305", 520, R.DIM)],
                      "THE GUEST'S OWN SCREENSHOT OF THE PANEL WINDOW, 1280 X 800."))
    for name, tag, cells, txt in [
            ("3-policy.png", "t1", [("LEG", "1", 140, R.TEAL), ("SCENE", "POWER ON, POLICY FIRST", 760, R.TEXT), ("SHOWS", "IMMUTABLE POLICY, -P 17, TYPES", 600, R.DIM)],
             "SIX PROCESSES, SIX UIDS, SIX SECPOL TYPES. POLICY LOADED BEFORE ANY SERVICE."),
            ("4-faults.png", "tf", [("LEG", "3", 140, R.TEAL), ("SCENE", "BREAK IT MID-APPROACH", 760, R.TEXT), ("SHOWS", "KILL, FREEZE, KILL THE DISPLAY", 600, R.DIM)],
             "DECODER KILLED 1.0 S, FROZEN 3.85 S (HAM + SLM), DISPLAY 1.0 S. THE TA NEVER MOVED."),
            ("5-latency.png", "tl", [("LEG", "4", 140, R.TEAL), ("SCENE", "RADIO TO ALARM", 760, R.TEXT), ("SHOWS", "TRACELOGGER, 1X AND 10X FLOOD", 600, R.DIM)],
             "FRAME TO CHIME 34 MS P50. 10X FLOOD: P99 92 MS. 0 MISSED DEADLINES."),
            ("6-sender-ablation.png", "t3", [("LEG", "5", 140, R.TEAL), ("SCENE", "WHO MAY TALK TO WHOM", 760, R.TEXT), ("SHOWS", "SENDER CHECKS, ONE REMOVED", 600, R.DIM)],
             "WITH THE ANNUNCIATOR'S SENDER CHECK REMOVED, THE PANEL'S TYPE CAN SILENCE IT."),
            ("7-attack-on-off.png", "t5", [("LEG", "6", 140, R.TEAL), ("SCENE", "THE SAME ATTACK, POLICY ON AND OFF", 760, R.TEXT), ("SHOWS", "SECURE VS OPEN IMAGE", 600, R.DIM)],
             "POLICY ON: REFUSED, 34.4 S OF WARNING. POLICY OFF: GRANTED, 6.8 S, HAM KILLED 2.")]:
        last = sorted(glob.glob(os.path.join(work, f"{tag}-*.png")))[-1]
        im = Image.open(last).convert("RGBA").crop((150, 150, 1770, 930))
        shots.append((name, im, cells, txt))
    shots = [x for x in shots if not x[0].startswith("x-")]
    for name, im, cells, txt in shots:
        mount(im, cells, os.path.join(OUT, name), txt)
        print("wrote", name)

    # thumbnail: the real TRAFFIC frame, the wordmark, one line
    fr = panel_frame(mkv, v(205.59) + 0.6, tmp)
    th = Image.new("RGBA", (1500, 1000), R.GLASS + (255,))
    pf = fr.resize((1500, 844), Image.LANCZOS)
    th.alpha_composite(pf, (0, 0))
    logo = Image.open(os.path.join(R.ROOT, "brand", "logo-wide.png")).convert("RGBA").resize((450, 150), Image.LANCZOS)
    th.alpha_composite(logo, (20, 846))
    p = R.Pic()
    p.im = p.im.resize((1500 * 2, 1000 * 2))
    from PIL import ImageDraw
    p.d = ImageDraw.Draw(p.im)
    p.im.paste((0, 0, 0, 0), (0, 0, 3000, 2000))
    p.text("TRAFFIC 34.4 S BEFORE CLOSEST APPROACH", 1470, 905, 26, R.AMBER, 3.2, "r")
    p.text("REAL DCA TRAFFIC, 1 JAN 2025. QNX 8.0.", 1470, 950, 18, R.DIM, 2.2, "r")
    ov = p.im.resize((1500, 1000), Image.LANCZOS)
    th.alpha_composite(ov)
    th.convert("RGB").save(os.path.join(OUT, "thumbnail.png"))
    print("wrote thumbnail.png")


if __name__ == "__main__":
    main()
