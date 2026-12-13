# SPDX-License-Identifier: GPL-3.0
#
# BMS MCU driver selection.
# The board sets PMIC_BMS_DRIVER to one of: scud / tws / null
# before add_subdirectory(common/bms ...).
#
# The library is INTERFACE on purpose: the selected .c file is compiled as
# part of the board target, so it inherits the board's RT-Thread / BSP
# include paths and compiler flags.

if(NOT DEFINED PMIC_BMS_DRIVER)
    message(FATAL_ERROR
        "common/bms: set PMIC_BMS_DRIVER (scud|tws|gf485|null) before add_subdirectory()")
endif()

string(TOLOWER "${PMIC_BMS_DRIVER}" _pmic_bms_lc)
if(_pmic_bms_lc STREQUAL "scud")
    set(_pmic_bms_src "${CMAKE_CURRENT_SOURCE_DIR}/bms_scud.c")
elseif(_pmic_bms_lc STREQUAL "tws")
    set(_pmic_bms_src "${CMAKE_CURRENT_SOURCE_DIR}/bms_tws.c")
elseif(_pmic_bms_lc STREQUAL "gf485")
    set(_pmic_bms_src "${CMAKE_CURRENT_SOURCE_DIR}/bms_gf485.c")
elseif(_pmic_bms_lc STREQUAL "null" OR _pmic_bms_lc STREQUAL "none")
    set(_pmic_bms_src "${CMAKE_CURRENT_SOURCE_DIR}/bms_null.c")
else()
    message(FATAL_ERROR "common/bms: unsupported PMIC_BMS_DRIVER=${PMIC_BMS_DRIVER}")
endif()

add_library(pmic_bms INTERFACE)
target_sources(pmic_bms INTERFACE "${_pmic_bms_src}")
target_include_directories(pmic_bms INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
