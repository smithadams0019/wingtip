/*
 * pn_qnx.h - the panel's QNX side: the alerter's picture in, Screen buffers out.
 */
#ifndef PN_QNX_H
#define PN_QNX_H

#include <stdbool.h>

#include "pn_geom.h"
#include "wt_ipc.h"

/* Check a reply from wingtip/alert: type, version and count. len = bytes received. */
bool pn_picture_ok(const wt_picture *pic, size_t len);

/* Copy the alerter's picture into the panel's own view (link, audio fields untouched). */
void pn_from_picture(const wt_picture *pic, pn_view *v);

#endif
