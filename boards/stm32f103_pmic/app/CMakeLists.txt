# Board application sources.
# The board sets PMIC_APP_UI / PMIC_APP_BMS before add_subdirectory(app).
set(_pmic_app_sources
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app_main.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app_state.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app_config.c
    ${CMAKE_CURRENT_SOURCE_DIR}/src/app_charge.c
)
if(PMIC_APP_BMS)
    list(APPEND _pmic_app_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/app_bms.c)
endif()
list(APPEND _pmic_app_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/app_host.c)
if(PMIC_APP_UI)
    list(APPEND _pmic_app_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/app_ui.c)
endif()

add_library(pmic_app INTERFACE)
target_sources(pmic_app INTERFACE ${_pmic_app_sources})
target_include_directories(pmic_app INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/inc)
