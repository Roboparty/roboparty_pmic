# Application layer: console parsing, Intel HEX and SCUD/TMP112 decoding.
# Header-only helpers, so the library only exports the include directory.
add_library(pmic_app INTERFACE)
target_include_directories(pmic_app INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/inc)
