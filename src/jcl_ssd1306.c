#include "jcl_ssd1306.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "jcl_fonts.h"
#include "jcl_icons.h"
#include "sdkconfig.h"
#include "jcl_no_heap.h"

#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "oled";

#define W     128
#define H_MAX 64
#define COLS  (W / 8)

static i2c_master_dev_handle_t s_dev;
static uint8_t                 s_fb[1 + W * H_MAX / 8]; /* 0x40 data prefix + pages */
static bool                    s_flip;
static int                     s_h = 32;                 /* 32 or 64 */
static int                     s_first;                  /* 128x64 menus: first row shown */

static bool                    cmds(const uint8_t *c, int n) {
    uint8_t b[24];
    b[0] = 0x00;
    memcpy(b + 1, c, n);
    return i2c_master_transmit(s_dev, b, n + 1, 50) == ESP_OK;
}

bool jcl_ssd1306_init(void *busp, uint8_t addr, int height) {
    i2c_master_bus_handle_t bus = busp;
    s_h                         = height == 64 ? 64 : 32;
    if (!bus || i2c_master_probe(bus, addr, 50) != ESP_OK) {
        return false;
    }
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(bus, &dc, &s_dev) != ESP_OK) return false;
    /* multiplex ratio = height - 1; COM pins: sequential for 32 rows, alternative for 64 */
    const uint8_t init[] = {0xAE, 0xD5, 0x80, 0xA8, (uint8_t)(s_h - 1), 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x00,
                            s_flip ? 0xA0 : 0xA1, s_flip ? 0xC0 : 0xC8, 0xDA, s_h == 64 ? 0x12 : 0x02, 0x81,
                            s_h == 64 ? 0xCF : 0x8F, 0xD9, 0xF1, 0xDB, 0x40};
    if (!cmds(init, sizeof(init))) return false;
    cmds((const uint8_t[]){0xA4, 0xA6, 0xAF}, 3);
    ESP_LOGI(TAG, "SSD1306 128x%d ready", s_h);
    return true;
}

void jcl_ssd1306_power(bool on) {
    if (s_dev) cmds((const uint8_t[]){on ? 0xAF : 0xAE}, 1);
}

void jcl_ssd1306_flip(bool flip) {
    s_flip = flip;
    if (s_dev) cmds((const uint8_t[]){flip ? 0xA0 : 0xA1, flip ? 0xC0 : 0xC8}, 2);
}

/* 8x16 glyphs into the page-organised buffer (line n = pages 2n and 2n+1). */
static void put_line(int line, const char *s) {
    for (int col = 0; col < COLS; col++) {
        unsigned ch = (unsigned char)(*s ? *s++ : ' ');
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t *g = jcl_font_8x16.bits + (ch - 32) * 16;
        for (int x = 0; x < 8; x++) {
            uint8_t top = 0, bot = 0;
            for (int y = 0; y < 8; y++) {
                if ((g[y] >> (7 - x)) & 1) top |= 1 << y;
                if ((g[y + 8] >> (7 - x)) & 1) bot |= 1 << y;
            }
            s_fb[1 + (line * 2) * W + col * 8 + x]     = top;
            s_fb[1 + (line * 2 + 1) * W + col * 8 + x] = bot;
        }
    }
}

/* 16x16 icon at text column col (two columns wide) of a 4-line screen line. */
static void put_icon(int line, int col, int icon) {
    const uint8_t *g = jcl_icon_bits(icon, 16);
    if (!g) return;
    for (int x = 0; x < 16; x++) {
        uint8_t top = 0, bot = 0;
        for (int y = 0; y < 8; y++) {
            if ((g[y * 2 + (x >> 3)] >> (7 - (x & 7))) & 1) top |= 1 << y;
            if ((g[(y + 8) * 2 + (x >> 3)] >> (7 - (x & 7))) & 1) bot |= 1 << y;
        }
        s_fb[1 + (line * 2) * W + col * 8 + x]     = top;
        s_fb[1 + (line * 2 + 1) * W + col * 8 + x] = bot;
    }
}

/* s into out[0..n), space-padded, cut with ".." rather than chopped. Not terminated. */
static void clip(char *out, const char *s, int n) {
    int len = (int)strlen(s);
    memset(out, ' ', (size_t)n);
    if (len <= n) {
        memcpy(out, s, (size_t)len);
    } else if (n >= 2) {
        memcpy(out, s, (size_t)n - 2);
        memcpy(out + n - 2, "..", 2);
    }
}

/*
 * One row in 16 columns (out: COLS + 1). With an icon: icon, value. Else:
 * marker, label, value right-aligned (the value wins, up to 9 columns).
 */
static void row_line(char *out, const jcl_view_row_t *r, bool sel, int *icon) {
    const char *label = r->kind == JCL_ROW_BACK ? "Back" : r->label;
    memset(out, ' ', COLS);
    out[COLS] = 0;
    *icon     = r->kind == JCL_ROW_INFO ? r->icon : 0;
    if (*icon && jcl_icon_bits(*icon, 16)) {
        clip(out + 3, r->value, COLS - 3); /* icon in columns 0-1 */
        return;
    }
    *icon  = 0;
    int vl = (int)strlen(r->value);
    if (vl > 9) vl = 9;
    out[0] = sel ? '>' : ' ';
    clip(out + 1, label, COLS - 1 - vl - (vl ? 1 : 0));
    if (vl) clip(out + COLS - vl, r->value, vl);
}

/* Toast: word-wrapped over n lines of 16 columns. */
static void wrap(char out[][COLS + 1], int n, const char *t) {
    for (int i = 0; i < n; i++) {
        while (*t == ' ') t++;
        int len = (int)strlen(t), cut = len;
        if (len > COLS) {
            cut = COLS;
            while (cut > 0 && t[cut] != ' ') cut--;
            if (cut == 0) cut = COLS;
        }
        snprintf(out[i], COLS + 1, "%.*s", cut, t);
        t += cut;
    }
}

/* 128x64: four lines, title + three rows (menus scroll with the selection, status pages cycle). */
static void render4(const jcl_view_t *v) {
    char l[4][COLS + 1];
    int  icons[4] = {0};
    memset(l, 0, sizeof(l));
    if (v->toast[0]) {
        wrap(l, 4, v->toast);
    } else {
        clip(l[0], v->title, COLS);
        if (v->sel >= 0 && v->sel < v->n_rows) {
            if (v->sel < s_first) s_first = v->sel;
            if (v->sel > s_first + 2) s_first = v->sel - 2;
        } else {
            int pages = (v->n_rows + 2) / 3;
            s_first   = pages ? (int)((esp_timer_get_time() / 3000000) % pages) * 3 : 0;
        }
        if (s_first > v->n_rows - 1) s_first = 0;
        for (int i = 0; i < 3 && s_first + i < v->n_rows; i++) {
            row_line(l[1 + i], &v->rows[s_first + i], s_first + i == v->sel, &icons[1 + i]);
        }
    }
    for (int i = 0; i < 4; i++) {
        put_line(i, l[i]);
        if (icons[i]) put_icon(i, 0, icons[i]);
    }
}

/*
 * Burn-in: every 3 minutes the frame moves one pixel, around a 2x2 square
 * (columns rotated in the buffer, rows through the display start line).
 */
static void orbit(void) {
    uint32_t step = (uint32_t)(esp_timer_get_time() / 180000000) % 4;
    int      dx = step == 1 || step == 2, dy = step >= 2;
    if (dx) {
        for (int pg = 0; pg < s_h / 8; pg++) {
            uint8_t *row  = &s_fb[1 + pg * W];
            uint8_t  last = row[W - 1];
            memmove(row + 1, row, W - 1);
            row[0] = last;
        }
    }
    cmds((const uint8_t[]){(uint8_t)(0x40 | (dy ? s_h - 1 : 0))}, 1);
}

void jcl_ssd1306_brightness(int pct) {
    if (pct < 1) pct = 1;
    if (pct > 100) pct = 100;
    if (s_dev) cmds((const uint8_t[]){0x81, (uint8_t)(pct * 255 / 100)}, 2);
}

void jcl_ssd1306_render(const jcl_view_t *v) {
    if (!s_dev) return;
    if (s_h == 64) {
        render4(v);
        goto send;
    }
    char a[COLS + 1], b[COLS + 1];
    if (v->toast[0]) {
        char t[2][COLS + 1];
        wrap(t, 2, v->toast);
        memcpy(a, t[0], sizeof(a));
        memcpy(b, t[1], sizeof(b));
    } else if (v->sel >= 0 && v->sel < v->n_rows) {
        const jcl_view_row_t *r = &v->rows[v->sel];
        snprintf(a, sizeof(a), ">%.15s", r->kind == JCL_ROW_BACK ? "Back" : r->label);
        snprintf(b, sizeof(b), "%16.16s", r->value);
    } else {
        /* status: title, then the rows one after the other */
        snprintf(a, sizeof(a), "%.16s", v->title);
        if (v->n_rows) {
            const jcl_view_row_t *r = &v->rows[(esp_timer_get_time() / 2000000) % v->n_rows];
            char                  line[80];
            snprintf(line, sizeof(line), "%s %s", r->label, r->value);
            snprintf(b, sizeof(b), "%.16s", line);
        } else {
            b[0] = 0;
        }
    }
    put_line(0, a);
    put_line(1, b);
send:
    orbit();
    cmds((const uint8_t[]){0x21, 0x00, W - 1, 0x22, 0x00, (uint8_t)(s_h / 8 - 1)}, 6);
    s_fb[0] = 0x40;
    i2c_master_transmit(s_dev, s_fb, 1 + W * s_h / 8, 100);
}
