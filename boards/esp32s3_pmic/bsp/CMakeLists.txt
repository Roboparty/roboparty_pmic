# Board support: pinout, board.c and the ESP-IDF platform port.
idf_component_register(
    SRCS "board.c" "port_esp.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_driver_gpio esp_driver_uart esp_driver_i2c esp_driver_ledc
        esp_adc esp_common esp_timer freertos nvs_flash
)
