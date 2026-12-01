/* Single WS2812 status LED (RMT). */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* False if there's no LED (gpio < 0) or the RMT channel can't be set up. */
bool jcl_status_led_init(int gpio);

/* Set the colour (no-op if unchanged or not initialised). */
void jcl_status_led_set(uint8_t r, uint8_t g, uint8_t b);

#ifdef __cplusplus
}
#endif
