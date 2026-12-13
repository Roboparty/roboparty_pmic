# Board pinout for the RPO nRF5340 carrier (also consumed by app.overlay DTS).
add_library(pmic_bsp INTERFACE)
target_include_directories(pmic_bsp INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
