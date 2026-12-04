/*
 * ILI9341 LCD, 320x240 landscape, 4-wire SPI. Like the RM67162 driver: no
 * frame buffer, 16-line strips painted into one static DMA buffer (~10 KB).
 * Backlight through LEDC PWM.
 */
#include "jcl_ili9341.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "jcl_paint.h"

static const char *TAG = "ili9341";

#define STRIP     JCL_PAINT_STRIP
#define W         JCL_ILI9341_W
#define H         JCL_ILI9341_H
#define BL_TIMER  LEDC_TIMER_1
#define BL_CH     LEDC_CHANNEL_1
#define BL_BITS   LEDC_TIMER_10_BIT
#define BL_MAX    ((1 << 10) - 1)

/* MADCTL */
#define MAD_MY    0x80
#define MAD_MX    0x40
#define MAD_MV    0x20
#define MAD_BGR   0x08

_Static_assert(JCL_ILI9341_H == JCL_PAINT_H, "painter layout is for 240-line panels");

static jcl_ili9341_cfg_t         s_cfg;
static esp_lcd_panel_io_handle_t s_io;
static uint16_t                  s_buf[W * STRIP] __attribute__((aligned(4)));
static SemaphoreHandle_t         s_done;
static StaticSemaphore_t         s_done_buf;
static bool                      s_ok, s_flip, s_on = true;
static int                       s_pct = 100;
static jcl_paint_t               s_paint = {.buf = s_buf, .w = W};

static bool                      on_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx) {
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_done, &hp);
    return hp == pdTRUE;
}

static void cmd(uint8_t c, const uint8_t *p, int n) { esp_lcd_panel_io_tx_param(s_io, c, p, n); }

static void madctl(void) {
    /* landscape (TFT_eSPI rotation 1); flipped 180 degrees is rotation 3 */
    uint8_t v = (s_flip ? MAD_MX | MAD_MY | MAD_MV : MAD_MV) | (s_cfg.bgr ? MAD_BGR : 0);
    cmd(0x36, &v, 1);
}

static void window(int y0, int y1) {
    cmd(0x2A, (const uint8_t[]){0, 0, (W - 1) >> 8, (W - 1) & 0xff}, 4);
    cmd(0x2B, (const uint8_t[]){y0 >> 8, y0 & 0xff, y1 >> 8, y1 & 0xff}, 4);
}

static void send_strip(int y) {
    window(y, y + STRIP - 1);
    esp_lcd_panel_io_tx_color(s_io, 0x2C, s_buf, sizeof(s_buf));
    xSemaphoreTake(s_done, pdMS_TO_TICKS(200));
}

static void backlight(int pct) {
    if (s_cfg.bl < 0) return;
    uint32_t duty = (uint32_t)(pct * BL_MAX / 100);
    if (s_cfg.bl_active_low) duty = BL_MAX - duty;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_CH, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_CH);
}

/* Power, VCOM and gamma as in TFT_eSPI's ILI9341_2_DRIVER (Freenove's setup for this panel). */
static const struct {
    uint8_t c, n, d[15];
} k_init[] = {
    {0xCF, 3, {0x00, 0xC1, 0x30}},
    {0xED, 4, {0x64, 0x03, 0x12, 0x81}},
    {0xE8, 3, {0x85, 0x00, 0x78}},
    {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},
    {0xF7, 1, {0x20}},
    {0xEA, 2, {0x00, 0x00}},
    {0xC0, 1, {0x10}},       /* power control 1 */
    {0xC1, 1, {0x00}},       /* power control 2 */
    {0xC5, 2, {0x30, 0x30}}, /* VCOM 1 */
    {0xC7, 1, {0xB7}},       /* VCOM 2 */
    {0x3A, 1, {0x55}},       /* RGB565 */
    {0xB1, 2, {0x00, 0x1A}}, /* frame rate */
    {0xB6, 3, {0x08, 0x82, 0x27}},
    {0xF2, 1, {0x00}}, /* 3-gamma off */
    {0x26, 1, {0x01}},
    {0xE0, 15, {0x0F, 0x2A, 0x28, 0x08, 0x0E, 0x08, 0x54, 0xA9, 0x43, 0x0A, 0x0F, 0x00, 0x00, 0x00, 0x00}},
    {0xE1, 15, {0x00, 0x15, 0x17, 0x07, 0x11, 0x06, 0x2B, 0x56, 0x3C, 0x05, 0x10, 0x0F, 0x3F, 0x3F, 0x0F}},
};

bool jcl_ili9341_init(const jcl_ili9341_cfg_t *cfg) {
    s_cfg = *cfg;

    /* backlight off until the first frame is on the panel */
    if (s_cfg.bl >= 0) {
        ledc_timer_config_t t = {.speed_mode      = LEDC_LOW_SPEED_MODE,
                                 .duty_resolution = BL_BITS,
                                 .timer_num       = BL_TIMER,
                                 .freq_hz         = 20000,
                                 .clk_cfg         = LEDC_AUTO_CLK};
        ledc_channel_config_t c = {.gpio_num   = s_cfg.bl,
                                   .speed_mode = LEDC_LOW_SPEED_MODE,
                                   .channel    = BL_CH,
                                   .timer_sel  = BL_TIMER,
                                   .duty       = s_cfg.bl_active_low ? BL_MAX : 0};
        if (ledc_timer_config(&t) != ESP_OK || ledc_channel_config(&c) != ESP_OK) {
            ESP_LOGW(TAG, "backlight PWM");
            s_cfg.bl = -1;
        }
    }
    if (s_cfg.rst >= 0) {
        gpio_config_t rst = {.pin_bit_mask = 1ULL << s_cfg.rst, .mode = GPIO_MODE_OUTPUT};
        gpio_config(&rst);
        gpio_set_level(s_cfg.rst, 0);
        vTaskDelay(pdMS_TO_TICKS(10));
        gpio_set_level(s_cfg.rst, 1);
        vTaskDelay(pdMS_TO_TICKS(120));
    }

    spi_bus_config_t bus = {
        .sclk_io_num     = s_cfg.sclk,
        .mosi_io_num     = s_cfg.mosi,
        .miso_io_num     = -1,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        .max_transfer_sz = W * STRIP * 2 + 16,
    };
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "spi bus");
        return false;
    }
    s_done                           = xSemaphoreCreateBinaryStatic(&s_done_buf);
    esp_lcd_panel_io_spi_config_t io = {
        .cs_gpio_num         = s_cfg.cs,
        .dc_gpio_num         = s_cfg.dc,
        .spi_mode            = 0,
        .pclk_hz             = 40 * 1000 * 1000,
        .trans_queue_depth   = 4,
        .on_color_trans_done = on_done,
        .lcd_cmd_bits        = 8,
        .lcd_param_bits      = 8,
    };
    if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io, &s_io) != ESP_OK) {
        ESP_LOGE(TAG, "panel io");
        return false;
    }
    if (s_cfg.rst < 0) {
        cmd(0x01, NULL, 0); /* software reset */
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    for (size_t i = 0; i < sizeof(k_init) / sizeof(k_init[0]); i++) cmd(k_init[i].c, k_init[i].d, k_init[i].n);
    cmd(s_cfg.invert ? 0x21 : 0x20, NULL, 0);
    madctl();
    cmd(0x11, NULL, 0); /* sleep out */
    vTaskDelay(pdMS_TO_TICKS(120));
    s_ok = true;

    /* clear, then display and backlight on */
    memset(s_buf, 0, sizeof(s_buf));
    for (int y = 0; y < H; y += STRIP) send_strip(y);
    cmd(0x29, NULL, 0);
    backlight(s_pct);
    ESP_LOGI(TAG, "ready");
    return true;
}

void jcl_ili9341_power(bool on) {
    if (!s_ok) return;
    s_on = on;
    if (on) {
        cmd(0x11, NULL, 0);
        vTaskDelay(pdMS_TO_TICKS(5));
        cmd(0x29, NULL, 0);
        backlight(s_pct);
    } else {
        backlight(0);
        cmd(0x28, NULL, 0);
        cmd(0x10, NULL, 0); /* sleep in */
    }
}

void jcl_ili9341_brightness(int pct) {
    if (pct < 1) pct = 1;
    if (pct > 100) pct = 100;
    s_pct = pct;
    if (s_ok && s_on) backlight(pct);
}

void jcl_ili9341_flip(bool flip) {
    s_flip = flip;
    if (s_ok) madctl();
}

void jcl_ili9341_render(const jcl_view_t *v) {
    if (!s_ok) return;
    jcl_paint_scroll(&s_paint, v);
    jcl_paint_orbit(&s_paint, (uint32_t)(esp_timer_get_time() / 120000000)); /* burn-in: move every 2 min */
    for (s_paint.sy = 0; s_paint.sy < H; s_paint.sy += STRIP) {
        jcl_paint_strip(&s_paint, v);
        send_strip(s_paint.sy);
    }
}

int jcl_ili9341_hit(const jcl_view_t *v, int x, int y) {
    if (s_flip) {
        x = W - 1 - x;
        y = H - 1 - y;
    }
    return jcl_paint_hit(&s_paint, v, x, y);
}
