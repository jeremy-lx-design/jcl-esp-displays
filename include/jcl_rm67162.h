/* 536x240 RM67162 AMOLED over QSPI (e.g. Waveshare ESP32-S3-AMOLED-1.91), rendering jcl-esp-ui views. */
#pragma once

#include <stdbool.h>

#include "jcl_view.h"

#define JCL_RM67162_W 536
#define JCL_RM67162_H 240

typedef struct {
    int cs, clk, d0, d1, d2, d3, rst;   /* GPIOs */
} jcl_rm67162_cfg_t;

bool jcl_rm67162_init(const jcl_rm67162_cfg_t *cfg);
void jcl_rm67162_render(const jcl_view_t *v);
void jcl_rm67162_power(bool on);
void jcl_rm67162_brightness(int pct);
void jcl_rm67162_flip(bool flip);

/* Row under a point (panel coordinates), -2 for the header, -1 for nothing. */
int jcl_rm67162_hit(const jcl_view_t *v, int x, int y);
