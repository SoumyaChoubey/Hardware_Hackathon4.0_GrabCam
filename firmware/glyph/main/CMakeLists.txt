idf_component_register(SRCS "main.c" "heatmodel.c" "display.c" "gfx.c" "led_strip_encoder.c" "../../shared/gripper_link.c"
                       INCLUDE_DIRS "." "../../shared"
                       PRIV_REQUIRES esp_driver_ledc esp_driver_gpio esp_driver_uart esp_driver_rmt esp_driver_i2c
                                     esp_driver_usb_serial_jtag esp_driver_spi esp_driver_tsens vfs nvs_flash esp_psram esp_timer)
