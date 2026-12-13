# Board-level drivers: BMS protocols, GPIO/SPI helpers, OLED, EEPROM, WS2812
# and the LR1121 radio driver (vendored under drivers/lr1121).
file(GLOB_RECURSE _lr1121_sources "${CMAKE_CURRENT_LIST_DIR}/lr1121/*.c")

idf_component_register(
    SRCS
        "bms.c" "bms_scud.c" "bms_tws.c"
        "gpio.c" "spi.c"
        "oled.c" "eeprom.c" "ws2812.c"
        ${_lr1121_sources}
    INCLUDE_DIRS
        "."
        "lr1121"
        "lr1121/lr11xx_driver"
        "lr1121/lr1121_modem"
        "lr1121/lr1121_common"
        "lr1121/lr1121_printers"
    REQUIRES
        bsp
        esp_driver_gpio esp_driver_spi esp_driver_i2c esp_driver_rmt
        esp_common esp_timer freertos
)

target_compile_definitions(${COMPONENT_LIB} PRIVATE LR11XX_DISABLE_WARNINGS)
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=ignored-qualifiers
    -Wno-missing-braces
)
