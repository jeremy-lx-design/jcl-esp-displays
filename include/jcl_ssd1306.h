/* 128x32 SSD1306 over I2C: jcl-esp-ui views, two text lines at a time. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "jcl_view.h"

/* bus: i2c_master_bus_handle_t. False if nothing answers at addr. */
bool jcl_ssd1306_init(void *bus, uint8_t addr);
void jcl_ssd1306_render(const jcl_view_t *v);
void jcl_ssd1306_power(bool on);
void jcl_ssd1306_flip(bool flip);
