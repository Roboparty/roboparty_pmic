# GD32F503 board drivers.
set(_pmic_driver_sources
    ${CMAKE_CURRENT_SOURCE_DIR}/adc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/gpio.c
    ${CMAKE_CURRENT_SOURCE_DIR}/serial.c
    ${CMAKE_CURRENT_SOURCE_DIR}/pwm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/flash.c
    ${CMAKE_CURRENT_SOURCE_DIR}/ota_storage_flash.c
    ${CMAKE_CURRENT_SOURCE_DIR}/led_strip_ws2812.c
    ${CMAKE_CURRENT_SOURCE_DIR}/ch224.c
    ${CMAKE_CURRENT_SOURCE_DIR}/i2c_soft.c
    ${CMAKE_CURRENT_SOURCE_DIR}/tmp100.c
    ${CMAKE_CURRENT_SOURCE_DIR}/syscalls.c
    ${CMAKE_CURRENT_SOURCE_DIR}/sysmem.c
)

add_library(pmic_drivers INTERFACE)
target_sources(pmic_drivers INTERFACE ${_pmic_driver_sources})
target_include_directories(pmic_drivers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
