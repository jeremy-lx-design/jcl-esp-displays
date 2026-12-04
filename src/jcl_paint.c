#include "jcl_paint.h"

#include <stdio.h>
#include <string.h>

#include "jcl_fonts.h"
#include "jcl_icons.h"

/* RGB565, byte-swapped for the panel (it takes the high byte first). */
#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define SW(c)        ((uint16_t)((((c) >> 8) & 0xff) | (((c) & 0xff) << 8)))

static const uint16_t C_BG     = SW(RGB(0, 0, 0)); /* true black: no burn-in, no power on AMOLED */
static const uint16_t C_HEADER = SW(RGB(18, 26, 40));
static const uint16_t C_TEXT   = SW(RGB(225, 230, 235));
static const uint16_t C_DIM    = SW(RGB(115, 125, 140));
static const uint16_t C_ACCENT = SW(RGB(70, 150, 255));
static const uint16_t C_SEL    = SW(RGB(28, 64, 130));
static const uint16_t C_OK     = SW(RGB(90, 210, 130));
static const uint16_t C_WARN   = SW(RGB(245, 185, 70));
static const uint16_t C_BAD    = SW(RGB(240, 85, 85));
static const uint16_t C_TOAST  = SW(RGB(30, 90, 190));

#define STRIP   JCL_PAINT_STRIP
#define HDR_H   44
#define ROW_Y0  50
#define ROW_H   34
#define VISIBLE 5
#define FOOT_Y  220
#define ICON    24
#define PAD     14 /* left / right margin */

/* ---- primitives (clipped to the current strip, shifted by ox / oy) ---- */

static void fill(const jcl_paint_t *p, int x, int y, int w, int h, uint16_t c) {
    x += p->ox;
    y += p->oy;
    int y0 = y > p->sy ? y : p->sy, y1 = y + h < p->sy + STRIP ? y + h : p->sy + STRIP;
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (x + w > p->w) w = p->w - x;
    if (w <= 0) return;
    uint32_t c2 = (uint32_t)c << 16 | c;
    for (int py = y0; py < y1; py++) {
        uint16_t *q = &p->buf[(py - p->sy) * p->w + x], *e = q + w;
        if (((uintptr_t)q & 2) && q < e) *q++ = c;
        for (; q + 2 <= e; q += 2) *(uint32_t __attribute__((may_alias)) *)q = c2; /* two pixels */
        if (q < e) *q = c;
    }
}

/* 1-bit bitmap, w x h bits, rows MSB first, no padding. */
static void blit(const jcl_paint_t *p, int x, int y, const uint8_t *bits, int w, int h, uint16_t c) {
    x += p->ox;
    y += p->oy;
    if (y >= p->sy + STRIP || y + h <= p->sy) return;
    int gy0 = p->sy > y ? p->sy - y : 0, gy1 = p->sy + STRIP - y < h ? p->sy + STRIP - y : h;
    for (int gy = gy0; gy < gy1; gy++) {
        uint16_t *row = &p->buf[(y + gy - p->sy) * p->w];
        /* k: bit in the bitmap; a blank byte skips to the next one */
        for (int gx = 0, k = gy * w; gx < w; gx++, k++) {
            uint8_t b = bits[k >> 3];
            if (!b) {
                gx += 7 - (k & 7);
                k |= 7;
                continue;
            }
            if ((b >> (7 - (k & 7))) & 1) {
                int px = x + gx;
                if (px >= 0 && px < p->w) row[px] = c;
            }
        }
    }
}

/* Draws n chars of s. */
static void glyphs(const jcl_paint_t *p, int x, int y, const jcl_font_t *f, const char *s, int n, uint16_t c) {
    for (int i = 0; i < n && s[i]; i++, x += f->w) {
        unsigned ch = (unsigned char)s[i];
        if (ch < 32 || ch > 126) ch = '?';
        blit(p, x, y, f->bits + (ch - 32) * f->w * f->h / 8, f->w, f->h, c);
    }
}

typedef struct {
    const jcl_font_t *f;
    int               n;   /* chars drawn */
    int               dy;  /* vertical offset to centre on the big font's line */
    bool              cut; /* ends with ".." */
} fit_t;

/*
 * The biggest font (big, then the next one down, then 8x16) that fits s in
 * maxw, else 8x16 cut with "..". Text never gets chopped silently.
 */
static fit_t fit(const char *s, int maxw, const jcl_font_t *big) {
    static const jcl_font_t *const order[] = {&jcl_font_16x32, &jcl_font_12x24, &jcl_font_8x16};
    int                            len     = (int)strlen(s);
    fit_t                          r       = {0};
    for (int i = 0; i < 3; i++) {
        const jcl_font_t *f = order[i];
        if (f->h > big->h) continue;
        r.f  = f;
        r.dy = (big->h - f->h) / 2;
        if (len * f->w <= maxw) {
            r.n = len;
            return r;
        }
    }
    int fits = maxw / r.f->w;
    r.n      = fits > 2 ? fits - 2 : 0;
    r.cut    = true;
    return r;
}

static int fit_w(fit_t r) { return (r.n + (r.cut ? 2 : 0)) * r.f->w; }

static void draw_fit(const jcl_paint_t *p, int x, int y, fit_t r, const char *s, uint16_t c) {
    glyphs(p, x, y + r.dy, r.f, s, r.n, c);
    if (r.cut) glyphs(p, x + r.n * r.f->w, y + r.dy, r.f, "..", 2, c);
}

static uint16_t level_color(int lvl) { return lvl == JCL_LVL_BAD ? C_BAD : lvl == JCL_LVL_WARN ? C_WARN : C_OK; }

/* ---- view ----------------------------------------------------------- */

void jcl_paint_scroll(jcl_paint_t *p, const jcl_view_t *v) {
    if (v->sel < 0) {
        p->first = 0;
    } else {
        if (v->sel < p->first) p->first = v->sel;
        if (v->sel >= p->first + VISIBLE) p->first = v->sel - VISIBLE + 1;
    }
    if (p->first > v->n_rows - VISIBLE) p->first = v->n_rows - VISIBLE;
    if (p->first < 0) p->first = 0;
}

void jcl_paint_orbit(jcl_paint_t *p, uint32_t step) {
    /* nine positions within +-2 px, a full loop every 9 steps */
    static const int8_t k[9][2] = {{0, 0}, {2, 0}, {2, 2}, {0, 2}, {-2, 2}, {-2, 0}, {-2, -2}, {0, -2}, {2, -2}};
    p->ox                       = k[step % 9][0];
    p->oy                       = k[step % 9][1];
}

static void paint_row(const jcl_paint_t *p, const jcl_view_row_t *r, int y, bool sel) {
    const int W = p->w;
    if (sel) fill(p, 6, y - 2, W - 12, ROW_H - 2, C_SEL);

    bool        info  = r->kind == JCL_ROW_INFO;
    int         icon  = r->kind == JCL_ROW_BACK ? JCL_ICON_BACK : r->icon;
    const char *label = r->kind == JCL_ROW_BACK && !r->label[0] ? "Back" : r->label;
    uint16_t    lc    = r->kind == JCL_ROW_LOCKED || info ? C_DIM : r->kind == JCL_ROW_BACK ? C_ACCENT : C_TEXT;
    uint16_t    vc    = r->kind == JCL_ROW_LOCKED ? C_DIM : info && r->level != JCL_LVL_OK ? level_color(r->level) : C_TEXT;
    const uint8_t *ib = jcl_icon_bits(icon, ICON);

    if (ib) {
        /* icon in place of the label (BACK keeps its word), the value gets the rest of the row */
        uint16_t ic = info && r->level != JCL_LVL_OK ? level_color(r->level) : lc;
        blit(p, PAD, y + 3, ib, ICON, ICON, ic);
        int x = PAD + ICON + 10;
        if (r->kind == JCL_ROW_BACK) {
            fit_t f = fit(label, W - x - PAD, &jcl_font_12x24);
            draw_fit(p, x, y + 3, f, label, lc);
            return;
        }
        if (r->value[0]) {
            fit_t f = fit(r->value, W - x - PAD - 4, &jcl_font_12x24);
            draw_fit(p, x, y + 3, f, r->value, vc);
        }
        return;
    }

    /* label left, value right; the value wins, up to 56% of the row */
    int   avail = W - 2 * PAD - 4;
    fit_t fv    = {0};
    int   vw    = 0;
    if (r->value[0]) {
        fv = fit(r->value, avail * 56 / 100, &jcl_font_12x24);
        vw = fit_w(fv);
    }
    fit_t fl = fit(label, avail - vw - (vw ? 16 : 0), &jcl_font_12x24);
    draw_fit(p, PAD + 4, y + 3, fl, label, lc);
    if (vw) draw_fit(p, W - PAD - 4 - vw, y + 3, fv, r->value, vc);
}

/* Toast: word-wrapped, 12x24 if it fits on 2 lines, else 8x16 on up to 4. */
static void paint_toast(const jcl_paint_t *p, const jcl_view_t *v) {
    const int W = p->w;
    fill(p, 30, 70, W - 60, 100, v->toast_alert ? C_BAD : C_TOAST);
    static const jcl_font_t *const fonts[] = {&jcl_font_12x24, &jcl_font_8x16};
    for (int fi = 0; fi < 2; fi++) {
        const jcl_font_t *f    = fonts[fi];
        int               maxc = (W - 80) / f->w, maxl = fi == 0 ? 2 : 4;
        const char       *t    = v->toast;
        const char       *ls[4];
        int               ln[4], n = 0;
        while (*t && n < maxl) {
            int len = (int)strlen(t), cut = len;
            if (len > maxc) {
                cut = maxc;
                while (cut > 0 && t[cut] != ' ') cut--;
                if (cut == 0) cut = maxc;
            }
            ls[n]   = t;
            ln[n++] = cut;
            t += cut;
            while (*t == ' ') t++;
        }
        if (*t && fi == 0) continue; /* doesn't fit: smaller font */
        int y = 120 - n * f->h / 2;
        for (int i = 0; i < n; i++, y += f->h) glyphs(p, (W - ln[i] * f->w) / 2, y, f, ls[i], ln[i], C_TEXT);
        return;
    }
}

void jcl_paint_strip(jcl_paint_t *p, const jcl_view_t *v) {
    const int W = p->w;
    /* the whole strip, unshifted */
    int       ox = p->ox, oy = p->oy;
    p->ox = p->oy = 0;
    fill(p, 0, p->sy, W, STRIP, C_BG);
    p->ox = ox;
    p->oy = oy;

    /* header: title left, status corner right (both shrink before they get cut) */
    fill(p, -4, -4, W + 8, HDR_H + 4, C_HEADER);
    fit_t fc = {0};
    int   cw = 0;
    if (v->corner[0]) {
        fc = fit(v->corner, W * 2 / 5, &jcl_font_12x24);
        cw = fit_w(fc);
    }
    fit_t ft = fit(v->title, W - 2 * PAD - cw - (cw ? 12 : 0), &jcl_font_16x32);
    draw_fit(p, PAD, 6, ft, v->title, C_TEXT);
    if (cw) draw_fit(p, W - PAD - cw, 10, fc, v->corner, level_color(v->corner_level));

    /* rows */
    for (int k = 0; k < VISIBLE; k++) {
        int i = p->first + k;
        if (i >= v->n_rows) break;
        paint_row(p, &v->rows[i], ROW_Y0 + k * ROW_H, i == v->sel);
    }
    /* scroll indicator */
    if (v->n_rows > VISIBLE) {
        int track = VISIBLE * ROW_H;
        int h     = track * VISIBLE / v->n_rows;
        int y     = ROW_Y0 + (track - h) * p->first / (v->n_rows - VISIBLE);
        fill(p, W - 5, y, 3, h, C_DIM);
    }

    /* footer: hint, page dots */
    if (v->hint[0]) {
        fit_t fh = fit(v->hint, W - 2 * PAD - v->n_pages * 16, &jcl_font_8x16);
        draw_fit(p, PAD, FOOT_Y + 2, fh, v->hint, C_DIM);
    }
    for (int i = 0; i < v->n_pages; i++) {
        fill(p, W - 20 - (v->n_pages - 1 - i) * 16, FOOT_Y + 6, 8, 8, i == v->page ? C_ACCENT : C_DIM);
    }

    if (v->toast[0]) paint_toast(p, v);
}

int jcl_paint_hit(const jcl_paint_t *p, const jcl_view_t *v, int x, int y) {
    (void)x;
    y -= p->oy;
    if (y < HDR_H) return -2;
    if (y < ROW_Y0 - 2 || y >= ROW_Y0 + VISIBLE * ROW_H) return -1;
    int i = p->first + (y - ROW_Y0 + 2) / ROW_H;
    return i < v->n_rows ? i : -1;
}
