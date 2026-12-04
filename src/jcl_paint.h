/*
 * Shared painter for the 240-pixel-high landscape panels (RM67162 536x240,
 * ILI9341 320x240): paints a jcl-esp-ui view in horizontal strips into a
 * caller-owned buffer, RGB565 byte-swapped (high byte first, as the panels
 * take it). Only the width differs between panels; the vertical layout is
 * the same. Rows with an icon show it instead of their label; text that
 * doesn't fit drops to a smaller font, then gets cut with "..". Private to
 * jcl-esp-displays.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "jcl_view.h"

#define JCL_PAINT_H     240
#define JCL_PAINT_STRIP 16

typedef struct {
    uint16_t *buf;   /* w * JCL_PAINT_STRIP pixels */
    int       w;     /* panel width */
    int       sy;    /* first line of the strip being painted */
    int       first; /* first visible row (scroll), from jcl_paint_scroll */
    int       ox, oy; /* burn-in shift, from jcl_paint_orbit */
} jcl_paint_t;

/* Updates p->first so the selected row is visible. Call once per frame. */
void jcl_paint_scroll(jcl_paint_t *p, const jcl_view_t *v);

/* Burn-in: shifts the whole frame around a +-2 px orbit, one position per step (e.g. per minute). */
void jcl_paint_orbit(jcl_paint_t *p, uint32_t step);

/* Paints the strip at p->sy. */
void jcl_paint_strip(jcl_paint_t *p, const jcl_view_t *v);

/* Row under a point in painted coordinates, -2 for the header, -1 for nothing. */
int  jcl_paint_hit(const jcl_paint_t *p, const jcl_view_t *v, int x, int y);
