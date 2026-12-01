#include "jcl_ssd1306.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "jcl_fonts.h"
#include "sdkconfig.h"
#include "jcl_no_heap.h"

#include "driver/i2c_master.h"
#include "esp_log.h"

static const char *TAG = "oled";

#define W    128
#define H    32
#define COLS (W / 8)

static i2c_master_dev_handle_t s_dev;
static uint8_t                 s_fb[1 + W * H / 8]; /* 0x40 data prefix + pages */
static bool                    s_flip;

static bool                    cmds(const uint8_t *c, int n) {
    uint8_t b[24];
    b[0] = 0x00;
    memcpy(b + 1, c, n);
    return i2c_master_transmit(s_dev, b, n + 1, 50) == ESP_OK;
}

bool jcl_ssd1306_init(void *busp, uint8_t addr) {
    i2c_master_bus_handle_t bus = busp;
    if (!bus || i2c_master_probe(bus, addr, 50) != ESP_OK) {
        return false;
    }
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = addr, .scl_speed_hz = 400000};
    if (i2c_master_bus_add_device(bus, &dc, &s_dev) != ESP_OK) return false;
    static const uint8_t init[] = {0xAE, 0xD5, 0x80, 0xA8, 0x1F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20,
                                   0x00, 0xA1, 0xC8, 0xDA, 0x02, 0x81, 0x8F, 0xD9, 0xF1, 0xDB, 0x40};
    if (!cmds(init, sizeof(init))) return false;
    cmds((const uint8_t[]){0xA4, 0xA6, 0xAF}, 3);
    ESP_LOGI(TAG, "SSD1306 128x32 ready");
    return true;
}

void jcl_ssd1306_power(bool on) {
    if (s_dev) cmds((const uint8_t[]){on ? 0xAF : 0xAE}, 1);
}

void jcl_ssd1306_flip(bool flip) {
    s_flip = flip;
    if (s_dev) cmds((const uint8_t[]){flip ? 0xA0 : 0xA1, flip ? 0xC0 : 0xC8}, 2);
}

/* 8x16 glyphs into the page-organised buffer (line 0 = pages 0-1, line 1 = pages 2-3). */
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

void jcl_ssd1306_render(const jcl_view_t *v) {
    if (!s_dev) return;
    char a[COLS + 1], b[COLS + 1];
    if (v->toast[0]) {
        snprintf(a, sizeof(a), "%.16s", v->toast);
        snprintf(b, sizeof(b), "%.16s", strlen(v->toast) > 16 ? v->toast + 16 : "");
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
    cmds((const uint8_t[]){0x21, 0x00, W - 1, 0x22, 0x00, H / 8 - 1}, 6);
    s_fb[0] = 0x40;
    i2c_master_transmit(s_dev, s_fb, sizeof(s_fb), 100);
}
