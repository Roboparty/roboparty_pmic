#ifndef PMIC_UI_OLED_H
#define PMIC_UI_OLED_H

#include <stdint.h>

int oled_init(void);
void oled_clear(void);
void oled_show_string(uint8_t x, uint8_t page, const char *text);

#endif
