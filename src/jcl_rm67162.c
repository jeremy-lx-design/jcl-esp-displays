/*
 * RM67162 AMOLED, 536x240 landscape, QSPI. No frame buffer: each frame is
 * painted in 16-line strips into one internal DMA buffer and sent strip by
 * strip, so the whole display costs ~17 KB of RAM, allocated statically.
 */
#include "jcl_rm67162.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "jcl_no_heap.h"
#include "jcl_paint.h"

static const char *TAG = "rm67162";

#define STRIP        JCL_PAINT_STRIP
#define OP_CMD       0x02u
#define OP_COLOR     0x32u

_Static_assert(JCL_RM67162_H == JCL_PAINT_H, "painter layout is for 240-line panels");

static jcl_rm67162_cfg_t         s_pins;
static esp_lcd_panel_io_handle_t s_io;
static uint16_t                  s_buf[JCL_RM67162_W * STRIP] __attribute__((aligned(4)));
static SemaphoreHandle_t         s_done;
static StaticSemaphore_t         s_done_buf;
static bool                      s_ok, s_flip;
static jcl_paint_t               s_paint = {.buf = s_buf, .w = JCL_RM67162_W};

static bool                      on_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx) {
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_done, &hp);
    return hp == pdTRUE;
}

static void cmd(uint8_t c, const uint8_t *p, int n) {
    esp_lcd_panel_io_tx_param(s_io, (int)((OP_CMD << 24) | ((uint32_t)c << 8)), p, n);
}

static void madctl(void) {
    /* 0xF0 = landscape as on the Waveshare demo; flipping 180 degrees toggles MY and MX. */
    uint8_t v = s_flip ? 0x30 : 0xF0;
    cmd(0x36, &v, 1);
}

bool jcl_rm67162_init(const jcl_rm67162_cfg_t *cfg) {
    s_pins            = *cfg;
    gpio_config_t rst = {.pin_bit_mask = 1ULL << s_pins.rst, .mode = GPIO_MODE_OUTPUT};
    gpio_config(&rst);
    gpio_set_level(s_pins.rst, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(s_pins.rst, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    spi_bus_config_t bus = {
        .sclk_io_num     = s_pins.clk,
        .data0_io_num    = s_pins.d0,
        .data1_io_num    = s_pins.d1,
        .data2_io_num    = s_pins.d2,
        .data3_io_num    = s_pins.d3,
        .max_transfer_sz = JCL_RM67162_W * STRIP * 2 + 16,
    };
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "spi bus");
        return false;
    }
    s_done                           = xSemaphoreCreateBinaryStatic(&s_done_buf);
    esp_lcd_panel_io_spi_config_t io = {
        .cs_gpio_num         = s_pins.cs,
        .dc_gpio_num         = -1,
        .spi_mode            = 0,
        .pclk_hz             = 40 * 1000 * 1000,
        .trans_queue_depth   = 4,
        .on_color_trans_done = on_done,
        .lcd_cmd_bits        = 32,
        .lcd_param_bits      = 8,
        .flags.quad_mode     = true,
    };
    if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io, &s_io) != ESP_OK) {
        ESP_LOGE(TAG, "panel io");
        return false;
    }
    cmd(0x11, NULL, 0); /* sleep out */
    vTaskDelay(pdMS_TO_TICKS(120));
    madctl();
    cmd(0x3A, (const uint8_t[]){0x55}, 1); /* RGB565 */
    cmd(0x2A, (const uint8_t[]){0x00, 0x00, (JCL_RM67162_W - 1) >> 8, (JCL_RM67162_W - 1) & 0xff}, 4);
    cmd(0x2B, (const uint8_t[]){0x00, 0x00, (JCL_RM67162_H - 1) >> 8, (JCL_RM67162_H - 1) & 0xff}, 4);
    cmd(0x51, (const uint8_t[]){0x00}, 1);
    s_ok = true;

    /* clear before turning on */
    memset(s_buf, 0, sizeof(s_buf));
    for (int y = 0; y < JCL_RM67162_H; y += STRIP) {
        cmd(0x2A, (const uint8_t[]){0, 0, (JCL_RM67162_W - 1) >> 8, (JCL_RM67162_W - 1) & 0xff}, 4);
        cmd(0x2B, (const uint8_t[]){y >> 8, y & 0xff, (y + STRIP - 1) >> 8, (y + STRIP - 1) & 0xff}, 4);
        esp_lcd_panel_io_tx_color(s_io, (int)((OP_COLOR << 24) | (0x2Cu << 8)), s_buf, sizeof(s_buf));
        xSemaphoreTake(s_done, pdMS_TO_TICKS(200));
    }
    cmd(0x29, NULL, 0); /* display on */
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "ready");
    return true;
}

void jcl_rm67162_power(bool on) {
    if (!s_ok) return;
    cmd(on ? 0x29 : 0x28, NULL, 0);
}

void jcl_rm67162_brightness(int pct) {
    if (!s_ok) return;
    if (pct < 1) pct = 1;
    if (pct > 100) pct = 100;
    uint8_t v = (uint8_t)(pct * 255 / 100);
    cmd(0x51, &v, 1);
}

void jcl_rm67162_flip(bool flip) {
    s_flip = flip;
    if (s_ok) madctl();
}

void jcl_rm67162_render(const jcl_view_t *v) {
    if (!s_ok) return;
    jcl_paint_scroll(&s_paint, v);
    jcl_paint_orbit(&s_paint, (uint32_t)(esp_timer_get_time() / 120000000)); /* burn-in: move every 2 min */
    for (s_paint.sy = 0; s_paint.sy < JCL_RM67162_H; s_paint.sy += STRIP) {
        jcl_paint_strip(&s_paint, v);
        int y0 = s_paint.sy, y1 = y0 + STRIP - 1;
        cmd(0x2A, (const uint8_t[]){0, 0, (JCL_RM67162_W - 1) >> 8, (JCL_RM67162_W - 1) & 0xff}, 4);
        cmd(0x2B, (const uint8_t[]){y0 >> 8, y0 & 0xff, y1 >> 8, y1 & 0xff}, 4);
        esp_lcd_panel_io_tx_color(s_io, (int)((OP_COLOR << 24) | (0x2Cu << 8)), s_buf, sizeof(s_buf));
        xSemaphoreTake(s_done, pdMS_TO_TICKS(200));
    }
}

int jcl_rm67162_hit(const jcl_view_t *v, int x, int y) {
    if (s_flip) {
        x = JCL_RM67162_W - 1 - x;
        y = JCL_RM67162_H - 1 - y;
    }
    return jcl_paint_hit(&s_paint, v, x, y);
}
