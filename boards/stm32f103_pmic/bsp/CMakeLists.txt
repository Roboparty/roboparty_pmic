# Board HAL contract (bsp.h), implemented by the board's drivers.
add_library(pmic_bsp INTERFACE)
target_include_directories(pmic_bsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
