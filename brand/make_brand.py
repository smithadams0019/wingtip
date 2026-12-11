#!/usr/bin/env python3
"""Draw the Wingtip logo from the panel's own stroke font and colours.

  python3 brand/make_brand.py            -> brand/logo.svg, logo-1024.png, logo-512.png,
                                            logo-wide.svg, logo-wide.png, mark.svg
Needs Pillow for the PNGs (the SVGs need nothing). The letters come from the glyph table in
src/panel/pn_font.c, so the wordmark is the same lettering the cockpit display uses. The
colours are the panel's "night glass" palette from src/panel/pn_scene.c.

The mark is a small traffic picture: our own aircraft seen from above (heading up, wingtips
in the Wingtip teal), one traffic advisory (the filled amber circle, descending) and one
other aircraft (the hollow cyan diamond).
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

GLASS = "#05090D"
PLOT = "#0A141C"
RULE = "#17252F"
GRID = "#2A4052"
TEXT = "#E4ECF1"
DIM = "#8093A2"
AMBER = "#FFB31F"
CYAN = "#5FD0E6"
TEAL = "#3CC8B4"
WHITE = "#F4F7F9"


def load_font():
    src = open(os.path.join(ROOT, "src", "panel", "pn_font.c"), encoding="utf-8").read()
    glyphs = {}
    for ch, strokes in re.findall(r"\{'(\\?.)', \"([0-9a-f ]*)\"\}", src):
        ch = ch[-1]
        runs = []
        for run in strokes.split():
            pts = [(int(run[i], 16), int(run[i + 1], 16)) for i in range(0, len(run), 2)]
            runs.append(pts)
        glyphs[ch] = runs
    if "W" not in glyphs:
        sys.exit("could not read the glyph table in src/panel/pn_font.c")
    return glyphs


FONT = load_font()


def text_paths(s, x, y, h, advance=1.25):
    """Polylines for s, cap height h, left edge x, baseline y (SVG y grows down)."""
    k = h / 12.0
    out = []
    for i, ch in enumerate(s.upper()):
        ox = x + i * 8 * k * advance
        for run in FONT.get(ch, []):
            out.append([(ox + px * k, y - py * k) for px, py in run])
    return out


def text_width(s, h, advance=1.25):
    k = h / 12.0
    return (len(s) - 1) * 8 * k * advance + 8 * k


class Canvas:
    """Collects shapes once; writes them as SVG and rasterises them with Pillow."""

    def __init__(self, w, h):
        self.w, self.h, self.items = w, h, []

    def rect(self, x, y, w, h, fill=None, stroke=None, sw=0):
        self.items.append(("rect", x, y, w, h, fill, stroke, sw))

    def lines(self, polys, colour, sw):
        for p in polys:
            self.items.append(("poly", p, colour, sw))

    def circle(self, cx, cy, r, fill=None, stroke=None, sw=0):
        self.items.append(("circle", cx, cy, r, fill, stroke, sw))

    def polygon(self, pts, fill=None, stroke=None, sw=0):
        self.items.append(("polygon", pts, fill, stroke, sw))

    def svg(self):
        o = [f'<svg xmlns="http://www.w3.org/2000/svg" width="{self.w}" height="{self.h}" '
             f'viewBox="0 0 {self.w} {self.h}">']
        for it in self.items:
            if it[0] == "rect":
                _, x, y, w, h, f, s, sw = it
                o.append(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" '
                         f'fill="{f or "none"}"' + (f' stroke="{s}" stroke-width="{sw}"' if s else "") + "/>")
            elif it[0] == "poly":
                _, p, c, sw = it
                if len(p) == 1:
                    p = [p[0], p[0]]
                d = " ".join(f"{x:.1f},{y:.1f}" for x, y in p)
                o.append(f'<polyline points="{d}" fill="none" stroke="{c}" stroke-width="{sw:.1f}" '
                         'stroke-linecap="round" stroke-linejoin="round"/>')
            elif it[0] == "circle":
                _, cx, cy, r, f, s, sw = it
                o.append(f'<circle cx="{cx:.1f}" cy="{cy:.1f}" r="{r:.1f}" fill="{f or "none"}"'
                         + (f' stroke="{s}" stroke-width="{sw}"' if s else "") + "/>")
            elif it[0] == "polygon":
                _, p, f, s, sw = it
                d = " ".join(f"{x:.1f},{y:.1f}" for x, y in p)
                o.append(f'<polygon points="{d}" fill="{f or "none"}"'
                         + (f' stroke="{s}" stroke-width="{sw}" stroke-linejoin="round"' if s else "") + "/>")
        o.append("</svg>\n")
        return "\n".join(o)

    def png(self, path, size=None, ss=4):
        from PIL import Image, ImageDraw
        W, H = self.w * ss, self.h * ss
        im = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        d = ImageDraw.Draw(im)

        def cap(x, y, r, c):
            d.ellipse([x - r, y - r, x + r, y + r], fill=c)

        for it in self.items:
            if it[0] == "rect":
                _, x, y, w, h, f, s, sw = it
                d.rectangle([x * ss, y * ss, (x + w) * ss - 1, (y + h) * ss - 1], fill=f,
                            outline=s, width=int(sw * ss) if s else 0)
            elif it[0] == "poly":
                _, p, c, sw = it
                q = [(x * ss, y * ss) for x, y in p]
                r = sw * ss / 2
                if len(q) > 1:
                    d.line(q, fill=c, width=max(1, int(round(sw * ss))))
                for x, y in q:
                    cap(x, y, r, c)
            elif it[0] == "circle":
                _, cx, cy, r, f, s, sw = it
                box = [(cx - r) * ss, (cy - r) * ss, (cx + r) * ss, (cy + r) * ss]
                d.ellipse(box, fill=f, outline=s, width=int(sw * ss) if s else 0)
            elif it[0] == "polygon":
                _, p, f, s, sw = it
                q = [(x * ss, y * ss) for x, y in p]
                if f:
                    d.polygon(q, fill=f)
                if s:
                    d.line(q + [q[0]], fill=s, width=int(sw * ss), joint="curve")
                    for x, y in q:
                        cap(x, y, sw * ss / 2, s)
        size = size or (self.w, self.h)
        im.resize(size, Image.LANCZOS).save(path)


def mark(c, cx, cy, s):
    """The traffic picture, centred on (cx, cy), s = scale (1.0 fits a 560 px box)."""
    # own aircraft, heading up: fuselage, swept wing, tailplane
    w = 20 * s
    c.lines([[(cx, cy - 150 * s), (cx, cy + 140 * s)]], WHITE, w)
    c.lines([[(cx - 190 * s, cy + 30 * s), (cx, cy - 20 * s), (cx + 190 * s, cy + 30 * s)]], WHITE, w)
    c.lines([[(cx - 70 * s, cy + 140 * s), (cx, cy + 118 * s), (cx + 70 * s, cy + 140 * s)]], WHITE, w * 0.85)
    # the wingtips, in teal: short upturned winglets at both ends
    for side in (-1, 1):
        x0 = cx + side * 190 * s
        c.lines([[(x0, cy + 30 * s), (x0 + side * 16 * s, cy - 18 * s)]], TEAL, w * 1.25)
    # traffic advisory: filled amber circle, ahead and right, descending (arrow down)
    tx, ty = cx + 205 * s, cy - 185 * s
    c.circle(tx, ty, 50 * s, fill=AMBER)
    c.lines([[(tx + 82 * s, ty - 46 * s), (tx + 82 * s, ty + 40 * s)],
             [(tx + 64 * s, ty + 20 * s), (tx + 82 * s, ty + 42 * s), (tx + 100 * s, ty + 20 * s)]],
            AMBER, 11 * s)
    # other traffic: hollow cyan diamond, behind and left
    dx, dy, r = cx - 215 * s, cy + 190 * s, 38 * s
    c.polygon([(dx, dy - r), (dx + r, dy), (dx, dy + r), (dx - r, dy)], stroke=CYAN, sw=9 * s)


def square(size=1024):
    c = Canvas(size, size)
    u = size / 1024
    c.rect(0, 0, size, size, fill=GLASS)
    # the display unit's glass, inset, with a thin rule like the panel's
    c.rect(56 * u, 56 * u, 912 * u, 912 * u, fill=PLOT, stroke=RULE, sw=4 * u)
    mark(c, 500 * u, 430 * u, 1.08 * u)
    word = "WINGTIP"
    h = 112 * u
    wpx = text_width(word, h)
    x0 = (size - wpx) / 2 - 14 * u
    c.lines(text_paths(word, x0, 880 * u, h), TEXT, 15 * u)
    c.circle(x0 + wpx + 32 * u, 872 * u, 12 * u, fill=TEAL)
    return c


def wide(w=1200, h=400):
    c = Canvas(w, h)
    c.rect(0, 0, w, h, fill=GLASS)
    c.rect(18, 18, w - 36, h - 36, fill=PLOT, stroke=RULE, sw=2)
    mark(c, 205, 205, 0.5)
    c.lines(text_paths("WINGTIP", 420, 205, 88), TEXT, 11)
    c.circle(420 + text_width("WINGTIP", 88) + 24, 199, 8, fill=TEAL)
    c.lines(text_paths("ADS-B IN TRAFFIC ALERT", 422, 270, 26), DIM, 3.4)
    c.lines(text_paths("ON QNX 8.0", 422, 312, 26), DIM, 3.4)
    return c


def mark_only(size=512):
    c = Canvas(size, size)
    mark(c, size / 2, size / 2 + 6, size / 560)
    return c


def main():
    out = HERE
    sq = square(1024)
    open(os.path.join(out, "logo.svg"), "w").write(sq.svg())
    wd = wide()
    open(os.path.join(out, "logo-wide.svg"), "w").write(wd.svg())
    open(os.path.join(out, "mark.svg"), "w").write(mark_only().svg())
    try:
        import PIL  # noqa: F401
    except ImportError:
        print("Pillow not installed: wrote the SVGs only")
        return
    sq.png(os.path.join(out, "logo-1024.png"))
    sq.png(os.path.join(out, "logo-512.png"), size=(512, 512))
    wd.png(os.path.join(out, "logo-wide.png"))
    print("wrote brand/logo.svg, logo-1024.png, logo-512.png, logo-wide.svg, logo-wide.png, mark.svg")


if __name__ == "__main__":
    main()
