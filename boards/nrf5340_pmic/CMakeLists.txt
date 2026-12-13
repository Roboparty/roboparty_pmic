cmake_minimum_required(VERSION 3.20.0)
if(NOT BOARD STREQUAL "nrf5340dk/nrf5340/cpuapp")
  message(FATAL_ERROR "Use -DBOARD=nrf5340dk/nrf5340/cpuapp with the RPO overlay")
endif()
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(roboparty_nrf5340_pmic)

add_subdirectory(app)
add_subdirectory(bsp)

target_sources(app PRIVATE src/main.c)
target_include_directories(app PRIVATE inc)
target_link_libraries(app PRIVATE pmic_app pmic_bsp)
