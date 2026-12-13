#ifndef PORT_ESP_H
#define PORT_ESP_H

#include <stdint.h>
#include <esp_err.h>

esp_err_t port_esp_init(void);
uint64_t port_esp_uptime_ms(void);

#endif
