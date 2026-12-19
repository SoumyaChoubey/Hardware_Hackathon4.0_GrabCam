idf_component_register(SRCS "main.c" "game.c" "led_strip_encoder.c" INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_driver_rmt esp_driver_usb_serial_jtag vfs nvs_flash esp_timer)
