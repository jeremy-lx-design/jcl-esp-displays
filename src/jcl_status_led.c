#include "jcl_status_led.h"

#include "esp_log.h"
#include "led_strip.h"
#include "jcl_no_heap.h"

static const char        *TAG = "led";
static led_strip_handle_t s_led;

bool                      jcl_status_led_init(int gpio) {
    if (gpio < 0) return false;
    led_strip_config_t     strip = {.strip_gpio_num = gpio, .max_leds = 1, .led_model = LED_MODEL_WS2812};
    led_strip_rmt_config_t rmt = {.resolution_hz = 10 * 1000 * 1000};
    if (led_strip_new_rmt_device(&strip, &rmt, &s_led) != ESP_OK) {
        ESP_LOGW(TAG, "no LED on GPIO %d", gpio);
        s_led = NULL;
        return false;
    }
    led_strip_clear(s_led);
    return true;
}

void jcl_status_led_set(uint8_t r, uint8_t g, uint8_t b) {
    static uint32_t last = 0xffffffff;
    uint32_t        rgb  = (r << 16) | (g << 8) | b;
    if (!s_led || rgb == last) return;
    last = rgb;
    led_strip_set_pixel(s_led, 0, r, g, b);
    led_strip_refresh(s_led);
}
