/*
 * pn_scene.c - composes the Wingtip traffic display.
 *
 * Palette ("night glass"): a blue-black background, a slightly lifted plot disc, slate
 * grid lines, cool cyan for traffic, amber reserved for the advisory and nothing else,
 * red only for a lost alerter link, green only for a healthy one.
 */
#include "pn_scene.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PN_PI 3.14159265358979323846

const uint32_t pn_col_glass = PN_RGB(0x05, 0x09, 0x0D);
const uint32_t pn_col_ta = PN_RGB(0xFF, 0xB3, 0x1F);
const uint32_t pn_col_traffic = PN_RGB(0x5F, 0xD0, 0xE6);
const uint32_t pn_col_own = PN_RGB(0xF4, 0xF7, 0xF9);

#define COL_PLOT PN_RGB(0x0A, 0x14, 0x1C)
#define COL_GRID PN_RGB(0x2A, 0x40, 0x52)
#define COL_RULE PN_RGB(0x17, 0x25, 0x30)
#define COL_TEXT PN_RGB(0xE4, 0xEC, 0xF1)
#define COL_DIM PN_RGB(0x80, 0x93, 0xA2)
#define COL_FAINT PN_RGB(0x4B, 0x5D, 0x6B)
#define COL_RED PN_RGB(0xEF, 0x4B, 0x4B)
#define COL_GREEN PN_RGB(0x47, 0xC9, 0x8A)
#define COL_INK PN_RGB(0x14, 0x0E, 0x02)
#define COL_WINGTIP PN_RGB(0x3C, 0xC8, 0xB4)

/* Plot geometry in design pixels. */
#define PLOT_CX 420.0
#define PLOT_CY 392.0
#define PLOT_R 282.0
#define COL_X 770.0 /* right column */
#define COL_W 478.0

pn_layout pn_layout_for(int w, int h)
{
    pn_layout L;
    double kx = (double)w / PN_DESIGN_W, ky = (double)h / PN_DESIGN_H;
    L.k = kx < ky ? kx : ky;
    L.ox = (w - PN_DESIGN_W * L.k) / 2.0;
    L.oy = (h - PN_DESIGN_H * L.k) / 2.0;
    L.cx = L.ox + PLOT_CX * L.k;
    L.cy = L.oy + PLOT_CY * L.k;
    L.radius = PLOT_R * L.k;
    return L;
}

/* Drawing in design coordinates. */
typedef struct {
    pn_canvas *c;
    pn_layout L;
} pen;

static double X(const pen *p, double x) { return p->L.ox + x * p->L.k; }
static double Y(const pen *p, double y) { return p->L.oy + y * p->L.k; }

static void text(const pen *p, double x, double y, double size, double weight, uint32_t col,
                 int align, const char *s)
{
    pn_text(p->c, X(p, x), Y(p, y), size * p->L.k, weight * p->L.k, col, align, s);
}

static void rect(const pen *p, double x, double y, double w, double h, uint32_t col)
{
    pn_rect(p->c, (int)lround(X(p, x)), (int)lround(Y(p, y)), (int)lround(w * p->L.k),
            (int)lround(h * p->L.k), col);
}

static void frame(const pen *p, double x, double y, double w, double h, double t, uint32_t col)
{
    int tt = (int)lround(t * p->L.k);
    pn_frame(p->c, (int)lround(X(p, x)), (int)lround(Y(p, y)), (int)lround(w * p->L.k),
             (int)lround(h * p->L.k), tt < 1 ? 1 : tt, col);
}

static void line(const pen *p, double x0, double y0, double x1, double y1, double w,
                 uint32_t col)
{
    pn_line(p->c, X(p, x0), Y(p, y0), X(p, x1), Y(p, y1), w * p->L.k, col);
}

/* ------------------------------------------------------------------------- the plot */

static void compass(const pen *p, const pn_view *v)
{
    const pn_layout *L = &p->L;
    pn_disc(p->c, L->cx, L->cy, L->radius, COL_PLOT);
    pn_ring(p->c, L->cx, L->cy, L->radius, 1.6 * L->k, COL_GRID);

    double trk = v->own_valid ? v->own_trk_deg : 0.0;
    static const char *const card[12] = {"N", "3", "6", "E", "12", "15", "S", "21", "24", "W", "30", "33"};
    for (int d = 0; d < 360; d += 10) {
        double a = (d - trk) * PN_PI / 180.0, s = sin(a), co = cos(a);
        bool major = d % 30 == 0;
        double r0 = L->radius, r1 = L->radius - (major ? 15.0 : 8.0) * L->k;
        pn_line(p->c, L->cx + r0 * s, L->cy - r0 * co, L->cx + r1 * s, L->cy - r1 * co,
                (major ? 2.0 : 1.3) * L->k, major ? COL_DIM : COL_GRID);
        if (major) {
            double rl = L->radius - 33.0 * L->k, sz = 14.0 * L->k;
            pn_text(p->c, L->cx + rl * s, L->cy - rl * co - sz / 2, sz, 1.8 * L->k, COL_DIM,
                    PN_CENTRE, card[d / 30]);
        }
    }

    /* Half-range ring: twelve dots, as on a TCAS display. */
    for (int d = 0; d < 360; d += 30) {
        double a = d * PN_PI / 180.0, r = L->radius / 2.0;
        pn_disc(p->c, L->cx + r * sin(a), L->cy - r * cos(a), 2.4 * L->k, COL_DIM);
    }

    /* Lubber line and track box at the top of the ring. */
    double top = PLOT_CY - PLOT_R;
    line(p, PLOT_CX, top - 2, PLOT_CX, top + 22, 2.4, COL_TEXT);
    double tri[6] = {X(p, PLOT_CX - 9), Y(p, top - 14), X(p, PLOT_CX + 9), Y(p, top - 14),
                     X(p, PLOT_CX), Y(p, top - 3)};
    pn_convex(p->c, tri, 3, COL_TEXT);
    rect(p, PLOT_CX - 68, top - 50, 136, 34, pn_col_glass);
    frame(p, PLOT_CX - 68, top - 50, 136, 34, 1.6, COL_DIM);
    char buf[32];
    if (v->own_valid)
        snprintf(buf, sizeof buf, "TRK %03.0f", fmod(round(v->own_trk_deg), 360.0));
    else
        snprintf(buf, sizeof buf, "TRK ---");
    text(p, PLOT_CX, top - 42, 18, 2.2, COL_TEXT, PN_CENTRE, buf);
}

static void range_labels(const pen *p, double scale_nm)
{
    char buf[16];
    double a = 225.0 * PN_PI / 180.0;
    double ro = PLOT_R + 18, ri = PLOT_R / 2 + 16;
    snprintf(buf, sizeof buf, "%g NM", scale_nm);
    text(p, PLOT_CX + ro * sin(a), PLOT_CY - ro * cos(a), 15, 1.8, COL_DIM, PN_RIGHT, buf);
    snprintf(buf, sizeof buf, "%g", scale_nm / 2);
    text(p, PLOT_CX + ri * sin(a) - 6, PLOT_CY - ri * cos(a), 13, 1.6, COL_FAINT, PN_RIGHT, buf);
}

static void ownship(const pen *p)
{
    double cx = PLOT_CX, cy = PLOT_CY;
    line(p, cx, cy - 16, cx, cy + 14, 3.2, pn_col_own);        /* fuselage */
    line(p, cx - 16, cy + 1, cx + 16, cy + 1, 3.2, pn_col_own); /* wings */
    line(p, cx - 6, cy + 13, cx + 6, cy + 13, 2.6, pn_col_own); /* tailplane */
    /* the wingtips, in Wingtip's own colour */
    pn_disc(p->c, X(p, cx - 17), Y(p, cy + 1), 2.6 * p->L.k, COL_WINGTIP);
    pn_disc(p->c, X(p, cx + 17), Y(p, cy + 1), 2.6 * p->L.k, COL_WINGTIP);
}

static void trend_arrow(pn_canvas *c, double x, double y, double k, int dir, uint32_t col)
{
    double h = 9.0 * k, w = 1.9 * k;
    pn_line(c, x, y + h, x, y - h, w, col);
    if (dir > 0) {
        pn_line(c, x, y - h, x - 4.5 * k, y - h + 5 * k, w, col);
        pn_line(c, x, y - h, x + 4.5 * k, y - h + 5 * k, w, col);
    } else {
        pn_line(c, x, y + h, x - 4.5 * k, y + h - 5 * k, w, col);
        pn_line(c, x, y + h, x + 4.5 * k, y + h - 5 * k, w, col);
    }
}

static void target(const pen *p, const pn_view *v, const pn_target *t, double scale_nm)
{
    const pn_layout *L = &p->L;
    double k = L->k;
    pn_pt q = pn_project(t->bearing_deg, t->range_nm, v->own_trk_deg, scale_nm, L->cx, L->cy,
                         L->radius);
    if (q.clipped && t->sym != PN_SYM_TA)
        return; /* only an advisory is pinned to the ring when it is out of range */
    uint32_t col = t->sym == PN_SYM_TA ? pn_col_ta : pn_col_traffic;
    double s = 10.0 * k;
    if (t->sym == PN_SYM_TA) {
        pn_disc(p->c, q.x, q.y, s, col);
        if (q.clipped) /* half outside: an open ring beyond the edge says "further out" */
            pn_ring(p->c, q.x, q.y, s + 4 * k, 1.6 * k, col);
    } else {
        double dia[8] = {q.x, q.y - s, q.x + s, q.y, q.x, q.y + s, q.x - s, q.y};
        if (t->sym == PN_SYM_PROXIMATE) {
            pn_convex(p->c, dia, 4, col);
        } else {
            for (int i = 0; i < 4; i++)
                pn_line(p->c, dia[2 * i], dia[2 * i + 1], dia[(2 * i + 2) % 8],
                        dia[(2 * i + 3) % 8], 2.0 * k, col);
        }
    }

    char tag[4];
    if (pn_alt_tag(t->rel_alt_ft, t->alt_reporting, tag)) {
        double sz = 15.0 * k;
        double ty = t->rel_alt_ft < 0 ? q.y + s + 5 * k : q.y - s - 5 * k - sz;
        pn_text(p->c, q.x, ty, sz, 2.0 * k, col, PN_CENTRE, tag);
    }
    int tr = pn_trend(t->vr_fpm);
    if (tr)
        trend_arrow(p->c, q.x + s + 9 * k, q.y, k, tr, col);
    if (t->sym == PN_SYM_TA) {
        char name[16];
        pn_target_name(t, name, sizeof name);
        double nx = q.x + s + (tr ? 20 : 8) * k;
        pn_text(p->c, nx, q.y - 6.5 * k, 13 * k, 1.7 * k, col, PN_LEFT, name);
    }
}

/* ------------------------------------------------------------------- the right column */

static void speaker_icon(const pen *p, double x, double y, uint32_t col, int waves, bool cross)
{
    double body[8] = {X(p, x), Y(p, y + 9), X(p, x + 8), Y(p, y + 9), X(p, x + 8),
                      Y(p, y + 21), X(p, x), Y(p, y + 21)};
    pn_convex(p->c, body, 4, col);
    double cone[8] = {X(p, x + 7), Y(p, y + 9), X(p, x + 18), Y(p, y + 1), X(p, x + 18),
                      Y(p, y + 29), X(p, x + 7), Y(p, y + 21)};
    pn_convex(p->c, cone, 4, col);
    for (int i = 0; i < waves; i++) {
        double r = (10.0 + 7.0 * i) * p->L.k, cx = X(p, x + 16), cy = Y(p, y + 15);
        for (int a = -45; a < 45; a += 6) {
            double a0 = a * PN_PI / 180.0, a1 = (a + 6) * PN_PI / 180.0;
            pn_line(p->c, cx + r * cos(a0), cy + r * sin(a0), cx + r * cos(a1),
                    cy + r * sin(a1), 2.2 * p->L.k, col);
        }
    }
    if (cross) {
        line(p, x + 26, y + 6, x + 42, y + 24, 2.4, col);
        line(p, x + 42, y + 6, x + 26, y + 24, 2.4, col);
    }
}

static void banner(const pen *p, const pn_view *v)
{
    double x = COL_X, y = 66, w = COL_W, h = 104;
    if (v->link != PN_LINK_UP) {
        frame(p, x, y, w, h, 3, COL_RED);
        text(p, x + w / 2, y + 24, 40, 4.6, COL_RED, PN_CENTRE, "TFC FAIL");
        text(p, x + w / 2, y + 76, 15, 1.8, COL_RED, PN_CENTRE,
             v->link == PN_LINK_WAIT ? "WAITING FOR THE ALERTER" : "ALERTER NOT ANSWERING");
        return;
    }
    if (v->level == 2) {
        rect(p, x, y, w, h, pn_col_ta);
        frame(p, x + 6, y + 6, w - 12, h - 12, 2, COL_INK);
        text(p, x + w / 2, y + 22, 58, 7.2, COL_INK, PN_CENTRE, "TRAFFIC");
        return;
    }
    frame(p, x, y, w, h, 1.6, COL_RULE);
    if (v->level == 1)
        text(p, x + w / 2, y + 40, 22, 2.6, pn_col_traffic, PN_CENTRE, "PROXIMATE TRAFFIC");
    else if (v->level == 3)
        text(p, x + w / 2, y + 40, 22, 2.6, COL_DIM, PN_CENTRE, "NO DATA");
    else
        text(p, x + w / 2, y + 40, 22, 2.6, COL_FAINT, PN_CENTRE, "NO ADVISORY");
}

static void label(const pen *p, double x, double y, const char *s)
{
    text(p, x, y, 12, 1.5, COL_FAINT, PN_LEFT, s);
}

static void advisory(const pen *p, const pn_view *v)
{
    int lead = v->link == PN_LINK_UP ? pn_lead_ta(v) : -1;
    if (lead < 0)
        return;
    const pn_target *t = &v->t[lead];
    char buf[64], name[16];
    pn_callout(t, v->own_trk_deg, buf, sizeof buf);
    text(p, COL_X, 186, 23, 2.8, pn_col_ta, PN_LEFT, buf);
    pn_target_name(t, name, sizeof name);
    text(p, COL_X, 226, 19, 2.3, COL_TEXT, PN_LEFT, name);
    pn_reason(t, buf, sizeof buf);
    text(p, COL_X + COL_W, 226, 19, 2.3, COL_TEXT, PN_RIGHT, buf);
    snprintf(buf, sizeof buf, "BY %s%s", pn_trip_name(t), t->caz ? "  COLLISION ZONE" : "");
    text(p, COL_X, 256, 13, 1.6, COL_DIM, PN_LEFT, buf);
    unsigned others = 0;
    for (unsigned i = 0; i < v->n; i++)
        if (v->t[i].sym == PN_SYM_TA && (int)i != lead)
            others++;
    if (others) {
        snprintf(buf, sizeof buf, "+%u MORE TA", others);
        text(p, COL_X + COL_W, 256, 13, 1.6, pn_col_ta, PN_RIGHT, buf);
    }
}

static void aural(const pen *p, const pn_view *v)
{
    double y = 296;
    rect(p, COL_X, y - 12, COL_W, 1.2, COL_RULE);
    label(p, COL_X, y, "AURAL");
    char buf[48];
    bool ta = v->level == 2 && v->link == PN_LINK_UP;
    switch (v->audio) {
    case PN_AUDIO_SPEAKER:
        speaker_icon(p, COL_X, y + 22, ta ? pn_col_ta : COL_DIM, ta ? 3 : 1, false);
        snprintf(buf, sizeof buf, ta ? "TRAFFIC CHIME  %u" : "SPEAKER ARMED  %u", v->chimes);
        break;
    case PN_AUDIO_EVENT:
        speaker_icon(p, COL_X, y + 22, ta ? pn_col_ta : COL_DIM, 0, true);
        snprintf(buf, sizeof buf, "TONE EVENT ONLY  %u", v->chimes);
        break;
    default:
        speaker_icon(p, COL_X, y + 22, COL_RED, 0, true);
        snprintf(buf, sizeof buf, "ANNUNCIATOR NOT READ");
        break;
    }
    text(p, COL_X + 64, y + 28, 18, 2.2, ta ? pn_col_ta : COL_TEXT, PN_LEFT, buf);
}

static void mode_block(const pen *p, const pn_view *v)
{
    double y = 376;
    rect(p, COL_X, y - 12, COL_W, 1.2, COL_RULE);
    label(p, COL_X, y, "ALERT MODE");
    text(p, COL_X, y + 22, 24, 2.9, COL_TEXT, PN_LEFT, pn_mode_name(v->mode));
    char buf[48];
    if (v->sl > 0 && v->mode != PN_MODE_LOWALT)
        snprintf(buf, sizeof buf, "%s  SL%d", pn_mode_detail(v->mode), v->sl);
    else
        snprintf(buf, sizeof buf, "%s", pn_mode_detail(v->mode));
    text(p, COL_X, y + 58, 14, 1.7, COL_DIM, PN_LEFT, buf);
}

static void own_block(const pen *p, const pn_view *v)
{
    double y = 470;
    rect(p, COL_X, y - 12, COL_W, 1.2, COL_RULE);
    label(p, COL_X, y, "OWN AIRCRAFT");
    char buf[48];
    snprintf(buf, sizeof buf, "%06X", (unsigned)(v->own_icao & 0xFFFFFFu));
    text(p, COL_X + COL_W, y, 12, 1.5, COL_FAINT, PN_RIGHT, buf);
    if (!v->own_valid) {
        text(p, COL_X, y + 26, 18, 2.2, COL_DIM, PN_LEFT, "NO OWN POSITION");
        return;
    }
    snprintf(buf, sizeof buf, "ALT %5.0f FT", v->own_alt_ft);
    text(p, COL_X, y + 26, 18, 2.2, COL_TEXT, PN_LEFT, buf);
    snprintf(buf, sizeof buf, "GS %3.0f KT", v->own_gs_kt);
    text(p, COL_X + COL_W, y + 26, 18, 2.2, COL_TEXT, PN_RIGHT, buf);
    snprintf(buf, sizeof buf, "VS %+5.0f FPM", v->own_vr_fpm);
    text(p, COL_X, y + 58, 18, 2.2, COL_TEXT, PN_LEFT, buf);
    snprintf(buf, sizeof buf, "TRK %03.0f", fmod(round(v->own_trk_deg), 360.0));
    text(p, COL_X + COL_W, y + 58, 18, 2.2, COL_TEXT, PN_RIGHT, buf);
}

static void header(const pen *p, const pn_view *v)
{
    text(p, 32, 20, 20, 2.8, COL_TEXT, PN_LEFT, "WINGTIP");
    pn_disc(p->c, X(p, 32 + pn_text_width(20, "WINGTIP") + 10), Y(p, 30), 3.0 * p->L.k,
            COL_WINGTIP);
    text(p, 32, 48, 11, 1.4, COL_FAINT, PN_LEFT, "ADS-B IN TRAFFIC");
    char buf[48];
    snprintf(buf, sizeof buf, "SRC %.1f S", v->src_s);
    text(p, COL_X + COL_W, 26, 14, 1.7, COL_DIM, PN_RIGHT, buf);
}

static void footer(const pen *p, const pn_view *v)
{
    double y = 664;
    rect(p, 32, y - 16, PN_DESIGN_W - 64, 1.2, COL_RULE);
    uint32_t dot = v->link == PN_LINK_UP ? COL_GREEN : COL_RED;
    pn_disc(p->c, X(p, 40), Y(p, y + 8), 5 * p->L.k, dot);
    char buf[96];
    if (v->link == PN_LINK_UP)
        snprintf(buf, sizeof buf, "ALERTER  %.1f S", v->link_age_s);
    else
        snprintf(buf, sizeof buf, "ALERTER  %s", v->link == PN_LINK_WAIT ? "WAITING" : "LOST");
    text(p, 56, y, 15, 1.8, COL_DIM, PN_LEFT, buf);
    snprintf(buf, sizeof buf, "50 MS DEADLINE  %u MISSED  WORST DECISION %.1f MS",
             v->deadline_misses, v->decide_max_us / 1000.0);
    text(p, COL_X + COL_W, y, 15, 1.8, v->deadline_misses ? pn_col_ta : COL_DIM, PN_RIGHT, buf);
}

void pn_draw(pn_canvas *c, const pn_view *v, double scale_nm)
{
    pen p = {c, pn_layout_for(c->w, c->h)};
    pn_clear(c, pn_col_glass);
    header(&p, v);
    compass(&p, v);
    range_labels(&p, scale_nm);
    if (v->link == PN_LINK_UP) {
        /* others first, then proximate, then advisories on top */
        for (int pass = PN_SYM_OTHER; pass <= PN_SYM_TA; pass++)
            for (unsigned i = 0; i < v->n && i < PN_MAX_TARGETS; i++)
                if ((int)v->t[i].sym == pass)
                    target(&p, v, &v->t[i], scale_nm);
    }
    ownship(&p);
    banner(&p, v);
    advisory(&p, v);
    aural(&p, v);
    mode_block(&p, v);
    own_block(&p, v);
    footer(&p, v);
}
