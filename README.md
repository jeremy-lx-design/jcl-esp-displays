# jcl-esp-displays

Display drivers rendering jcl-esp-ui views, and a status LED.

RM67162 536x240 AMOLED over QSPI and ILI9341 320x240 LCD over SPI (both painted in 16-line strips into one internal DMA buffer, about 17 KB and 10 KB, no frame buffer; same layout, only the width differs), SSD1306 128x32 or 128x64 OLED over I2C (the same views as text, two or four lines at a time), and a WS2812 status LED.

Part of the jcl libraries (category: ESP firmware). Used by [ble-tracking](https://github.com/jeremy-lx-design/ble-tracking).

## API

- `jcl_rm67162.h`
- `jcl_ili9341.h`
- `jcl_ssd1306.h`
- `jcl_status_led.h`

## Dependencies

- [jcl-esp-ui](https://github.com/jeremy-lx-design/jcl-esp-ui), [jcl-fonts](https://github.com/jeremy-lx-design/jcl-fonts), [jcl-esp-base](https://github.com/jeremy-lx-design/jcl-esp-base)
- ESP-IDF esp_lcd / spi / i2c / ledc; espressif/led_strip (component manager)

jcl libraries don't include their dependencies as submodules: the project
using them adds every jcl library it needs, once, side by side.

## Use

```
git submodule add https://github.com/jeremy-lx-design/jcl-esp-displays libs/jcl-esp-displays
```

ESP-IDF: add the folder to `EXTRA_COMPONENT_DIRS` in your project's CMakeLists.txt and
`REQUIRES jcl-esp-displays` in your component.

## License

MIT, see LICENSE.
