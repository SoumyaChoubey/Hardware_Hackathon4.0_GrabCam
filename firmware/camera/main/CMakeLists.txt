idf_component_register(SRCS "main.c" "vision.c" "shape.c" "../../shared/gripper_link.c"
                       INCLUDE_DIRS "." "../../shared"
                       PRIV_REQUIRES esp32-camera driver nvs_flash esp_psram esp_timer)
