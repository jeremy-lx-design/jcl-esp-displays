/* 320x240 (landscape) ILI9341 LCD over SPI (e.g. Freenove FNK0104AB 2.8"), rendering jcl-esp-ui views. */
#pragma once

#include <stdbool.h>

#include "jcl_view.h"

#define JCL_ILI9341_W 320
#define JCL_ILI9341_H 240

typedef struct {
    int  sclk, mosi, cs, dc; /* GPIOs */
    int  rst;                /* -1: tied to the chip reset, a software reset is sent */
    int  bl;                 /* backlight GPIO (PWM), -1: none */
    bool bl_active_low;
    bool bgr;                /* panel colour order is BGR */
    bool invert;             /* IPS panels: colour inversion on */
} jcl_ili9341_cfg_t;

bool jcl_ili9341_init(const jcl_ili9341_cfg_t *cfg);
void jcl_ili9341_render(const jcl_view_t *v);
void jcl_ili9341_power(bool on);
void jcl_ili9341_brightness(int pct);
void jcl_ili9341_flip(bool flip);

/* Row under a point (panel coordinates), -2 for the header, -1 for nothing. */
int  jcl_ili9341_hit(const jcl_view_t *v, int x, int y);
