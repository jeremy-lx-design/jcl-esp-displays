/* 128x32 or 128x64 SSD1306 over I2C: jcl-esp-ui views as 8x16 text, two or four lines. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "jcl_view.h"

/* bus: i2c_master_bus_handle_t; height: 32 or 64. False if nothing answers at addr. */
bool jcl_ssd1306_init(void *bus, uint8_t addr, int height);
void jcl_ssd1306_render(const jcl_view_t *v);
void jcl_ssd1306_power(bool on);
void jcl_ssd1306_flip(bool flip);
void jcl_ssd1306_brightness(int pct); /* contrast */
