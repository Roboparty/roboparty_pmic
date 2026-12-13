# ESP-IDF entry component. ESP-IDF requires a component named "main";
# it only contains main.c and depends on the board folders.
idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    REQUIRES
        app bsp drivers
        freertos log esp_common app_update esp_partition
)
