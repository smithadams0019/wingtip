/*
 * pn_raster.c - coverage-based drawing into a 0x00RRGGBB buffer.
 */
#include "pn_raster.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

static inline double clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

void pn_clear(pn_canvas *c, uint32_t rgb)
{
    for (int y = 0; y < c->h; y++) {
        uint32_t *row = c->px + (size_t)y * (size_t)c->stride;
        for (int x = 0; x < c->w; x++)
            row[x] = rgb;
    }
}

void pn_rect(pn_canvas *c, int x, int y, int w, int h, uint32_t rgb)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->w ? c->w : x + w, y1 = y + h > c->h ? c->h : y + h;
    for (int j = y0; j < y1; j++) {
        uint32_t *row = c->px + (size_t)j * (size_t)c->stride;
        for (int i = x0; i < x1; i++)
            row[i] = rgb;
    }
}

void pn_frame(pn_canvas *c, int x, int y, int w, int h, int t, uint32_t rgb)
{
    pn_rect(c, x, y, w, t, rgb);
    pn_rect(c, x, y + h - t, w, t, rgb);
    pn_rect(c, x, y + t, t, h - 2 * t, rgb);
    pn_rect(c, x + w - t, y + t, t, h - 2 * t, rgb);
}

void pn_blend(pn_canvas *c, int x, int y, uint32_t rgb, double a)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h || a <= 0)
        return;
    uint32_t *p = c->px + (size_t)y * (size_t)c->stride + x;
    if (a >= 1) {
        *p = rgb;
        return;
    }
    unsigned k = (unsigned)(a * 256.0);
    uint32_t d = *p;
    unsigned r = (((rgb >> 16) & 0xFFu) * k + ((d >> 16) & 0xFFu) * (256u - k)) >> 8;
    unsigned g = (((rgb >> 8) & 0xFFu) * k + ((d >> 8) & 0xFFu) * (256u - k)) >> 8;
    unsigned b = ((rgb & 0xFFu) * k + (d & 0xFFu) * (256u - k)) >> 8;
    *p = PN_RGB(r, g, b);
}

/* Bounding box clipped to the canvas; false if empty. */
static int box(const pn_canvas *c, double x0, double y0, double x1, double y1, int *bx0,
               int *by0, int *bx1, int *by1)
{
    *bx0 = (int)floor(x0);
    *by0 = (int)floor(y0);
    *bx1 = (int)ceil(x1);
    *by1 = (int)ceil(y1);
    if (*bx0 < 0)
        *bx0 = 0;
    if (*by0 < 0)
        *by0 = 0;
    if (*bx1 > c->w - 1)
        *bx1 = c->w - 1;
    if (*by1 > c->h - 1)
        *by1 = c->h - 1;
    return *bx0 <= *bx1 && *by0 <= *by1;
}

void pn_line(pn_canvas *c, double x0, double y0, double x1, double y1, double width,
             uint32_t rgb)
{
    double hw = width / 2.0;
    int bx0, by0, bx1, by1;
    if (!box(c, fmin(x0, x1) - hw - 1, fmin(y0, y1) - hw - 1, fmax(x0, x1) + hw + 1,
             fmax(y0, y1) + hw + 1, &bx0, &by0, &bx1, &by1))
        return;
    double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    for (int y = by0; y <= by1; y++) {
        double py = y + 0.5;
        for (int x = bx0; x <= bx1; x++) {
            double px = x + 0.5;
            double t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
            t = clamp01(t);
            double ex = px - (x0 + t * dx), ey = py - (y0 + t * dy);
            double d = sqrt(ex * ex + ey * ey);
            double a = clamp01(hw + 0.5 - d);
            if (a > 0)
                pn_blend(c, x, y, rgb, a);
        }
    }
}

void pn_ring(pn_canvas *c, double cx, double cy, double r, double width, uint32_t rgb)
{
    double hw = width / 2.0, o = r + hw + 1;
    int bx0, by0, bx1, by1;
    if (!box(c, cx - o, cy - o, cx + o, cy + o, &bx0, &by0, &bx1, &by1))
        return;
    double in2 = (r - hw - 1) > 0 ? (r - hw - 1) * (r - hw - 1) : 0;
    for (int y = by0; y <= by1; y++) {
        double py = y + 0.5 - cy;
        for (int x = bx0; x <= bx1; x++) {
            double px = x + 0.5 - cx;
            double d2 = px * px + py * py;
            if (d2 < in2 || d2 > o * o)
                continue;
            double a = clamp01(hw + 0.5 - fabs(sqrt(d2) - r));
            if (a > 0)
                pn_blend(c, x, y, rgb, a);
        }
    }
}

void pn_disc(pn_canvas *c, double cx, double cy, double r, uint32_t rgb)
{
    int bx0, by0, bx1, by1;
    if (!box(c, cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, &bx0, &by0, &bx1, &by1))
        return;
    for (int y = by0; y <= by1; y++) {
        double py = y + 0.5 - cy;
        for (int x = bx0; x <= bx1; x++) {
            double px = x + 0.5 - cx;
            double a = clamp01(r + 0.5 - sqrt(px * px + py * py));
            if (a > 0)
                pn_blend(c, x, y, rgb, a);
        }
    }
}

void pn_convex(pn_canvas *c, const double *xy, int n, uint32_t rgb)
{
    if (n < 3)
        return;
    double minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1], area = 0;
    for (int i = 0; i < n; i++) {
        minx = fmin(minx, xy[2 * i]);
        maxx = fmax(maxx, xy[2 * i]);
        miny = fmin(miny, xy[2 * i + 1]);
        maxy = fmax(maxy, xy[2 * i + 1]);
        int j = (i + 1) % n;
        area += xy[2 * i] * xy[2 * j + 1] - xy[2 * j] * xy[2 * i + 1];
    }
    double sgn = area >= 0 ? 1.0 : -1.0;
    int bx0, by0, bx1, by1;
    if (!box(c, minx - 1, miny - 1, maxx + 1, maxy + 1, &bx0, &by0, &bx1, &by1))
        return;
    for (int y = by0; y <= by1; y++) {
        double py = y + 0.5;
        for (int x = bx0; x <= bx1; x++) {
            double px = x + 0.5, inside = 1e9;
            for (int i = 0; i < n; i++) {
                int j = (i + 1) % n;
                double ex = xy[2 * j] - xy[2 * i], ey = xy[2 * j + 1] - xy[2 * i + 1];
                double el = sqrt(ex * ex + ey * ey);
                if (el <= 0)
                    continue;
                /* signed distance to the edge line, positive inside */
                double d = sgn * (ex * (py - xy[2 * i + 1]) - ey * (px - xy[2 * i])) / el;
                if (d < inside)
                    inside = d;
            }
            double a = clamp01(inside + 0.5);
            if (a > 0)
                pn_blend(c, x, y, rgb, a);
        }
    }
}

/* ------------------------------------------------------------------------------- text */

#define GLYPH_W 8.0
#define GLYPH_H 12.0
#define ADVANCE 11.5

static int hexval(char ch)
{
    if (ch >= '0' && ch <= '9')
        return ch - '0';
    if (ch >= 'a' && ch <= 'f')
        return ch - 'a' + 10;
    return -1;
}

double pn_text_width(double size, const char *s)
{
    size_t n = strlen(s);
    if (n == 0)
        return 0;
    double u = size / GLYPH_H;
    return u * (ADVANCE * (double)(n - 1) + GLYPH_W);
}

double pn_text(pn_canvas *c, double x, double y_top, double size, double weight, uint32_t rgb,
               int align, const char *s)
{
    double w = pn_text_width(size, s), u = size / GLYPH_H;
    if (align == PN_CENTRE)
        x -= w / 2;
    else if (align == PN_RIGHT)
        x -= w;
    double base = y_top + size; /* glyph y = 0 sits here */
    for (const char *p = s; *p; p++, x += ADVANCE * u) {
        char ch = *p;
        if (ch >= 'a' && ch <= 'z')
            ch = (char)(ch - 'a' + 'A');
        const char *g = pn_glyph(ch);
        if (!g) {
            double q[8] = {x, y_top, x + GLYPH_W * u, y_top, x + GLYPH_W * u, base, x, base};
            for (int i = 0; i < 4; i++)
                pn_line(c, q[2 * i], q[2 * i + 1], q[(2 * i + 2) % 8], q[(2 * i + 3) % 8],
                        weight * 0.6, rgb);
            continue;
        }
        /* strokes: runs of 2-hex-digit points separated by spaces */
        double lx = 0, ly = 0;
        int have = 0;
        for (const char *q = g;; q++) {
            if (*q == ' ' || *q == '\0') {
                if (have == 1) /* a single point: a dot */
                    pn_line(c, lx, ly, lx, ly, weight, rgb);
                have = 0;
                if (*q == '\0')
                    break;
                continue;
            }
            int gx = hexval(q[0]), gy = hexval(q[1]);
            if (gx < 0 || gy < 0)
                break;
            q++;
            double px = x + gx * u, py = base - gy * u;
            if (have)
                pn_line(c, lx, ly, px, py, weight, rgb);
            lx = px;
            ly = py;
            have = have ? 2 : 1;
        }
    }
    return w;
}
