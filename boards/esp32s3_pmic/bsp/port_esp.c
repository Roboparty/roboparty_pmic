#include "port_esp.h"

#include <nvs_flash.h>
#include <esp_timer.h>

esp_err_t port_esp_init(void)
{
    esp_err_t result = nvs_flash_init();

    if (result == ESP_ERR_NVS_NO_FREE_PAGES || result == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        result = nvs_flash_init();
    }

    return result;
}

uint64_t port_esp_uptime_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000);
}
