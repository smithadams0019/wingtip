/*
 * pn_raster.h - a small anti-aliased software rasteriser for the panel.
 *
 * Pixels are 32-bit 0x00RRGGBB words, the layout of a Screen RGBX8888 buffer on x86.
 * Every shape is drawn by coverage: each pixel's distance to the ideal edge decides how
 * much of the colour it takes, so lines and rings stay smooth without a GPU.
 *
 * Text uses Wingtip's own stroke font (pn_font.c): glyphs are polylines on an 8 x 12
 * grid, drawn with the same line routine, the way avionics displays draw their
 * characters. No font files, no third-party code.
 */
#ifndef PN_RASTER_H
#define PN_RASTER_H

#include <stdint.h>

typedef struct {
    uint32_t *px;
    int w, h;
    int stride; /* in pixels */
} pn_canvas;

#define PN_RGB(r, g, b) ((uint32_t)(((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b)))

enum { PN_LEFT = 0, PN_CENTRE = 1, PN_RIGHT = 2 };

void pn_clear(pn_canvas *c, uint32_t rgb);
void pn_rect(pn_canvas *c, int x, int y, int w, int h, uint32_t rgb);
/* Rectangle outline of the given thickness, inside (x, y, w, h). */
void pn_frame(pn_canvas *c, int x, int y, int w, int h, int t, uint32_t rgb);

/* Blend one pixel: a in [0, 1]. */
void pn_blend(pn_canvas *c, int x, int y, uint32_t rgb, double a);

/* Line with round caps, width in pixels. */
void pn_line(pn_canvas *c, double x0, double y0, double x1, double y1, double width,
             uint32_t rgb);
/* Circle outline / filled disc. */
void pn_ring(pn_canvas *c, double cx, double cy, double r, double width, uint32_t rgb);
void pn_disc(pn_canvas *c, double cx, double cy, double r, uint32_t rgb);
/* Filled convex polygon (n points, xy pairs, any winding). */
void pn_convex(pn_canvas *c, const double *xy, int n, uint32_t rgb);

/* Stroke text. size = cap height in pixels, weight = stroke width in pixels.
 * Returns the advance width. Unknown characters draw as a small box. */
double pn_text(pn_canvas *c, double x, double y_top, double size, double weight, uint32_t rgb,
               int align, const char *s);
double pn_text_width(double size, const char *s);

/* Font table access, for tests: the stroke string of a character or NULL. */
const char *pn_glyph(char ch);

#endif
