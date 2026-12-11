"""Drawing, terminal and ffmpeg helpers for render.py and gallery.py (Wingtip video).

Palette and stroke font are the panel's own (src/panel/pn_scene.c, pn_font.c via brand/make_brand.py).
"""
import argparse
import json
import os
import re
import shutil
import statistics
import subprocess
import sys

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
SUB = os.path.dirname(HERE)
ROOT = os.path.dirname(SUB)
sys.path.insert(0, os.path.join(ROOT, "brand"))
import make_brand as brand  # noqa: E402  (glyph table + palette)

W, H, FPS = 1920, 1080, 30
GLASS = (5, 9, 13)
PLOT = (10, 20, 28)
RULE = (23, 37, 48)
GRID = (42, 64, 82)
TEXT = (228, 236, 241)
DIM = (128, 147, 162)
FAINT = (75, 93, 107)
AMBER = (255, 179, 31)
CYAN = (95, 208, 230)
TEAL = (60, 200, 180)
INK = (20, 14, 2)
MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
MONO_B = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"

# The take: TA ON (src 205.59 s in the alert log) is the first amber frame at 201.067 s.
SRC_OFFSET = 205.59 - 201.067
PANEL_CROP = "crop=1280:720:0:160"   # guest display inside the QEMU window, panel area

ENC = None


def encoder():
    global ENC
    if ENC is None:
        r = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True)
        ENC = ["-c:v", "h264_nvenc", "-preset", "p6", "-cq", "19"] if "h264_nvenc" in r.stdout \
            else ["-c:v", "libx264", "-preset", "medium", "-crf", "18"]
    return ENC + ["-pix_fmt", "yuv420p", "-r", str(FPS)]


# ------------------------------------------------------------------------------ drawing
class Pic:
    """A 1920x1080 RGBA picture drawn at 2x and reduced, so the strokes are smooth."""
    SS = 2

    def __init__(self, bg=GLASS):
        self.im = Image.new("RGBA", (W * self.SS, H * self.SS), bg + (255,) if bg else (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.im)

    def text(self, s, x, y, h, col, sw=None, align="l"):
        """Stroke-font text, cap height h, baseline y. Returns the width."""
        k = self.SS
        sw = sw or max(1.6, h / 9.0)
        wpx = brand.text_width(s, h)
        if align == "c":
            x -= wpx / 2
        elif align == "r":
            x -= wpx
        for run in brand.text_paths(s, x, y, h):
            q = [(px * k, py * k) for px, py in run]
            if len(q) > 1:
                self.d.line(q, fill=col, width=max(1, int(sw * k)))
            r = sw * k / 2
            for px, py in q:
                self.d.ellipse([px - r, py - r, px + r, py + r], fill=col)
        return wpx

    def rect(self, x, y, w, h, fill=None, outline=None, width=0):
        k = self.SS
        self.d.rectangle([x * k, y * k, (x + w) * k - 1, (y + h) * k - 1], fill=fill, outline=outline,
                         width=int(width * k))

    def line(self, pts, col, sw):
        k = self.SS
        self.d.line([(x * k, y * k) for x, y in pts], fill=col, width=int(sw * k))

    def mono(self, s, x, y, size, col, bold=False):
        f = ImageFont.truetype(MONO_B if bold else MONO, size * self.SS)
        self.d.text((x * self.SS, y * self.SS), s, font=f, fill=col)

    def save(self, path):
        self.im.resize((W, H), Image.LANCZOS).save(path)
        return path


def fit(s, h, maxw):
    while brand.text_width(s, h) > maxw and h > 10:
        h -= 1
    return h


def strip(p, y, cells, h=118):
    """A flight progress strip: boxes side by side, the first one teal-edged (leg number)."""
    x = 90
    total = W - 180
    p.rect(x, y, total, h, fill=PLOT, outline=GRID, width=2)
    p.rect(x, y, 10, h, fill=TEAL)
    cx = x + 10
    for i, (label, value, w, col) in enumerate(cells):
        if i:
            p.line([(cx, y), (cx, y + h)], GRID, 2)
        p.text(label, cx + 22, y + 32, 15, DIM, 2.0)
        vh = fit(value, 34 if i else 44, w - 44)
        p.text(value, cx + 22, y + 32 + 30 + vh, vh, col, max(2.4, vh / 8))
        cx += w


def note(p, s, y=1000, col=AMBER, sub=None):
    """The debrief note: a teal wingtip mark, then the finding in amber."""
    p.rect(0, y - 62, W, 104, fill=(5, 9, 13, 235))
    p.line([(96, y - 6), (112, y - 40)], TEAL, 8)
    h = fit(s.upper(), 34, W - 260)
    p.text(s, 140, y - 4, h, col, 3.6)
    if sub:
        p.text(sub, 140, y + 30, 15, DIM, 2.0)


# ------------------------------------------------------------------------------ segments
def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("ffmpeg failed: " + " ".join(cmd) + "\n" + r.stderr[-2000:])


def still(png, dur, out, fade=0.35):
    vf = f"fade=in:0:d={fade},fade=out:st={dur - fade}:d={fade}" if fade else "null"
    run(["ffmpeg", "-loglevel", "error", "-y", "-loop", "1", "-t", f"{dur}", "-i", png,
         "-vf", vf, *encoder(), out])
    return out


def sequence(frames, out):
    """frames: [(png, seconds)] -> one segment."""
    lst = out + ".txt"
    with open(lst, "w") as f:
        for png, d in frames:
            f.write(f"file '{png}'\nduration {d:.3f}\n")
        f.write(f"file '{frames[-1][0]}'\n")
    run(["ffmpeg", "-loglevel", "error", "-y", "-f", "concat", "-safe", "0", "-i", lst,
         "-vf", f"fps={FPS},format=yuv420p", *encoder(), out])
    return out


def panel_clip(mkv, t0, t1, speed, base_png, notes, out, bar=None):
    """Panel footage from video time t0..t1 at `speed`, on base_png, with timed notes.
    notes: [(png, start, end)] in output seconds. bar: (marker_png, x_of_src(src) expression)."""
    dur = (t1 - t0) / speed
    inputs = ["-ss", f"{t0}", "-t", f"{t1 - t0}", "-i", mkv, "-loop", "1", "-t", f"{dur}", "-i", base_png]
    for n, _, _ in notes:
        inputs += ["-loop", "1", "-t", f"{dur}", "-i", n]
    fc = [f"[0:v]{PANEL_CROP},setpts=(PTS-STARTPTS)/{speed},fps={FPS},scale=1360:765:flags=lanczos[p]",
          "[1:v][p]overlay=280:150[b0]"]
    last = "b0"
    idx = 2
    if bar:
        inputs += ["-loop", "1", "-t", f"{dur}", "-i", bar[0]]
        fc.append(f"[{last}][{2 + len(notes)}:v]overlay=x='{bar[1]}':y=104[bm]")
        last = "bm"
    for i, (_, a, b) in enumerate(notes):
        fc.append(f"[{last}][{idx + i}:v]overlay=0:0:enable='between(t,{a},{b})'[n{i}]")
        last = f"n{i}"
    fc.append(f"[{last}]fade=in:0:d=0.3,fade=out:st={dur - 0.3}:d=0.3[v]")
    run(["ffmpeg", "-loglevel", "error", "-y", *inputs, "-filter_complex", ";".join(fc),
         "-map", "[v]", "-t", f"{dur}", *encoder(), out])
    return out


# ------------------------------------------------------------------------------ terminal
PROOF = re.compile(r"Loading security policy|immutable|-P 17|Operation not permitted|accepted|"
                   r"refused|granted|stack up|Startup complete|wt_[a-z]+_t", re.I)


def term_frames(lines, title, work, tag, strip_cells, notes, max_gap=1.2, tail_hold=2.5, rows=20):
    """lines: [(t, src, text)] in arrival order -> [(png, dur)], one picture per new line.
    notes: [(index_of_line_from_which_shown, text)]."""
    frames = []
    shown = []
    t_prev = None
    cur_note = None
    for i, (t, src, s) in enumerate(lines):
        s = re.sub(r", serial log \S+", "", s)
        for at, txt in notes:
            if i == at:
                cur_note = txt
        shown.append((src, s))
        p = Pic()
        strip(p, 28, strip_cells, h=96)
        x0, y0, w, h = 150, 160, W - 300, 760
        p.rect(x0, y0, w, h, fill=(8, 13, 18), outline=RULE, width=2)
        p.rect(x0, y0, w, 44, fill=PLOT)
        p.text(title, x0 + 20, y0 + 30, 15, DIM, 2.0)
        view = shown[-rows:]
        for r, (sr, txt) in enumerate(view):
            yy = y0 + 62 + r * 33
            is_cmd = txt.startswith("# ") and sr in ("guest", "user") or txt.startswith("host$")
            if is_cmd:
                prompt = {"guest": "root@wingtip# ", "user": "qnxuser@wingtip$ "}.get(sr, "host$ ")
                body = txt[2:] if sr in ("guest", "user") else txt[6:]
                p.mono(prompt, x0 + 22, yy, 25, TEAL, bold=True)
                p.mono(body[:92], x0 + 22 + 15 * len(prompt), yy, 25, TEXT, bold=True)
            else:
                col = AMBER if PROOF.search(txt) else (190, 202, 210)
                p.mono(txt[:104], x0 + 22, yy, 25, col)
        if cur_note:
            note(p, cur_note)
        png = p.save(os.path.join(work, f"{tag}-{i:04d}.png"))
        if frames:
            gap = min(max(t - t_prev, 0.06), max_gap)
            frames[-1] = (frames[-1][0], gap)
        frames.append((png, tail_hold))
        t_prev = t
    return frames


def jsonl(path):
    out = []
    for l in open(path, encoding="utf-8"):
        o = json.loads(l)
        out.append((o["t"], o.get("src", "guest"), o["line"]))
    return out
