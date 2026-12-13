# Application layer: PMIC core state machine, UI, LoRa application protocol.
idf_component_register(
    SRCS
        "src/pmic_core.c"
        "src/pmic_ui.c"
        "src/lora_app.c"
        "src/lora_frame.c"
        "src/lr1121_config.c"
    INCLUDE_DIRS "inc"
    REQUIRES
        bsp drivers
        freertos log esp_timer esp_hw_support nvs_flash esp_common esp_driver_rmt
)

target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-missing-braces
    -Wno-error=ignored-qualifiers
)
