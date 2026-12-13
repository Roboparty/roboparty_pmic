cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Board folders are ordinary ESP-IDF components: app / bsp / drivers.
# ./main stays the ESP-IDF entry component (ESP-IDF requires a component
# named "main"); it only holds main.c and pulls in app/bsp/drivers.
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/app"
    "${CMAKE_CURRENT_LIST_DIR}/bsp"
    "${CMAKE_CURRENT_LIST_DIR}/drivers")

project(roboparty_pmic_esp32s3)
