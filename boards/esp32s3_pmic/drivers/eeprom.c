#include "eeprom.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "board_esp32s3.h"

#define EEPROM_I2C_ADDR 0x50u
#define EEPROM_SIZE 2048u
#define EEPROM_BLOCK_SIZE 256u
#define EEPROM_PAGE_SIZE 16u

static SemaphoreHandle_t s_eeprom_lock;

static int eeprom_lock(void)
{
    if (s_eeprom_lock == NULL) {
        s_eeprom_lock = xSemaphoreCreateMutex();
        if (s_eeprom_lock == NULL) {
            return -1;
        }
    }

    return xSemaphoreTake(s_eeprom_lock, portMAX_DELAY) == pdTRUE ? 0 : -1;
}

static uint8_t eeprom_device(uint16_t address)
{
    return (uint8_t)(EEPROM_I2C_ADDR | ((address >> 8) & 0x07u));
}

int eeprom_read(uint16_t address, uint8_t *data, size_t length)
{
    uint16_t cursor = address;

    if (data == NULL || length == 0u ||
        (size_t)address + length > EEPROM_SIZE ||
        eeprom_lock() != 0) {
        return -1;
    }

    while (length > 0u) {
        uint8_t word = (uint8_t)(cursor & 0xFFu);
        size_t chunk = EEPROM_BLOCK_SIZE - word;
        if (chunk > length) {
            chunk = length;
        }

        if (board_i2c_read(eeprom_device(cursor), word, data, chunk) != 0) {
            (void)xSemaphoreGive(s_eeprom_lock);
            return -1;
        }

        cursor = (uint16_t)(cursor + chunk);
        data += chunk;
        length -= chunk;
    }

    (void)xSemaphoreGive(s_eeprom_lock);
    return 0;
}

int eeprom_write(uint16_t address, const uint8_t *data, size_t length)
{
    uint16_t cursor = address;

    if (data == NULL || length == 0u ||
        (size_t)address + length > EEPROM_SIZE ||
        eeprom_lock() != 0) {
        return -1;
    }

    while (length > 0u) {
        uint8_t word = (uint8_t)(cursor & 0xFFu);
        size_t page_left = EEPROM_PAGE_SIZE - (word % EEPROM_PAGE_SIZE);
        size_t chunk = page_left;
        if (chunk > length) {
            chunk = length;
        }

        if (board_i2c_write(eeprom_device(cursor), word, data, chunk) != 0) {
            (void)xSemaphoreGive(s_eeprom_lock);
            return -1;
        }

        cursor = (uint16_t)(cursor + chunk);
        data += chunk;
        length -= chunk;
        vTaskDelay(pdMS_TO_TICKS(6));
    }

    (void)xSemaphoreGive(s_eeprom_lock);
    return 0;
}
