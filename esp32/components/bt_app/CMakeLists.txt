idf_component_register(
    SRCS "bt_app.c" "bt_app_i2s.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES bt nvs_flash esp_driver_i2s esp_driver_gpio esp_ringbuf
)
