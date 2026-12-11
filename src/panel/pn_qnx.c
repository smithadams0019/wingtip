/*
 * pn_qnx.c - wt_picture (docs/core-interfaces.md) to pn_view.
 */
#include "pn_qnx.h"

#include <stddef.h>
#include <string.h>

bool pn_picture_ok(const wt_picture *pic, size_t len)
{
    if (len < offsetof(wt_picture, t))
        return false;
    if (pic->hdr.type != WT_MSG_ALERT_PICTURE || pic->hdr.version != WT_IPC_VERSION)
        return false;
    if (pic->hdr.count > WT_PIC_MAX)
        return false;
    return len >= offsetof(wt_picture, t) + pic->hdr.count * sizeof pic->t[0];
}

void pn_from_picture(const wt_picture *pic, pn_view *v)
{
    v->mode = pic->mode;
    v->sl = pic->sl;
    v->level = pic->level;
    v->data_ended = pic->level == WT_LEVEL_NODATA;
    v->own_valid = pic->own_valid != 0;
    v->own_icao = pic->own_icao;
    v->own_trk_deg = pic->own_trk_deg;
    v->own_alt_ft = pic->own_alt_ft;
    v->own_gs_kt = pic->own_gs_kt;
    v->own_vr_fpm = pic->own_vr_fpm;
    v->src_s = pic->src_s;
    v->tick = pic->tick;
    v->deadline_misses = pic->deadline_misses;
    v->decide_max_us = pic->decide_max_us;
    v->late_max_us = pic->late_max_us;

    unsigned n = pic->hdr.count < PN_MAX_TARGETS ? pic->hdr.count : PN_MAX_TARGETS;
    v->n = n;
    for (unsigned i = 0; i < n; i++) {
        const wt_pic_target *s = &pic->t[i];
        pn_target *t = &v->t[i];
        memset(t, 0, sizeof *t);
        t->icao = s->icao;
        memcpy(t->callsign, s->callsign, sizeof t->callsign);
        t->callsign[sizeof t->callsign - 1] = '\0';
        t->category = s->category;
        t->sym = s->ta ? PN_SYM_TA : s->proximate ? PN_SYM_PROXIMATE : PN_SYM_OTHER;
        t->bearing_deg = s->g.bearing_deg;
        t->range_nm = s->g.range_nm;
        t->alt_reporting = s->g.alt_reporting;
        t->rel_alt_ft = s->g.rel_alt_ft;
        t->vr_fpm = s->vr_fpm;
        t->tau_s = s->g.tau_s;
        t->t_entry_s = s->g.t_entry_s;
        t->by_zone = s->g.by_zone;
        t->by_tcas = s->g.by_tcas;
        t->caz = s->g.caz;
    }
}
