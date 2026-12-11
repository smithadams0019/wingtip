/*
 * pn_scene.h - the Wingtip cockpit traffic display, drawn from a pn_view.
 *
 * Left: heading-up traffic plot (own aircraft at the centre, compass ring, half-range
 * ring of twelve dots). Right: the advisory column (TRAFFIC banner, clock-position
 * callout, intruder and reason, aural state, alert mode, own aircraft). Bottom: the
 * alerter link and its deadline record.
 */
#ifndef PN_SCENE_H
#define PN_SCENE_H

#include "pn_geom.h"
#include "pn_raster.h"

/* Design size; the scene scales to the canvas keeping its aspect. */
#define PN_DESIGN_W 1280
#define PN_DESIGN_H 720

typedef struct {
    double cx, cy, radius; /* plot centre and outer ring, canvas pixels */
    double k;              /* canvas pixels per design pixel */
    double ox, oy;         /* design origin on the canvas */
} pn_layout;

pn_layout pn_layout_for(int w, int h);

/* Draw everything. scale_nm is the outer ring's range (pn_range_pick). */
void pn_draw(pn_canvas *c, const pn_view *v, double scale_nm);

/* Palette, by name, for the tests and the log. */
extern const uint32_t pn_col_ta, pn_col_traffic, pn_col_own, pn_col_glass;

#endif
