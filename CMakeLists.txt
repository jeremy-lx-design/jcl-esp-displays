# jcl-esp-displays: display drivers rendering jcl-esp-ui views (RM67162 AMOLED, ILI9341 LCD,
# SSD1306 OLED) and a WS2812 status LED. ESP-IDF.
cmake_minimum_required(VERSION 3.16)
if(ESP_PLATFORM)
    idf_component_register(SRCS "src/jcl_paint.c" "src/jcl_rm67162.c" "src/jcl_ili9341.c" "src/jcl_ssd1306.c" "src/jcl_status_led.c"
                           INCLUDE_DIRS "include"
                           REQUIRES jcl-esp-ui jcl-fonts jcl-esp-base esp_lcd esp_driver_spi esp_driver_i2c
                                    esp_driver_gpio esp_driver_ledc esp_timer)
    return()
endif()
