# SPDX-License-Identifier: GPL-3.0
# OTA protocol and storage interface.
# INTERFACE library: the source is compiled as part of the board target so it
# inherits the board's RT-Thread / BSP include paths and compiler flags.
add_library(pmic_ota INTERFACE)
target_sources(pmic_ota INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/ota.c)
target_include_directories(pmic_ota INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/inc)
