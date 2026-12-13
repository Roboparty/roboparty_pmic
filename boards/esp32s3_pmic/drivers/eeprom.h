#ifndef PMIC_UI_EEPROM_H
#define PMIC_UI_EEPROM_H

#include <stddef.h>
#include <stdint.h>

int eeprom_read(uint16_t address, uint8_t *data, size_t length);
int eeprom_write(uint16_t address, const uint8_t *data, size_t length);

#endif
