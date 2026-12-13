#ifndef PMIC_UI_WS2812_H
#define PMIC_UI_WS2812_H

#include <stdint.h>

#define WS2812_LED_COUNT 32
#define WS2812_LED_DEFAULT 8

int ws2812_init(void);
void ws2812_set_count(uint8_t count);
uint8_t ws2812_count(void);
void ws2812_set(uint8_t red, uint8_t green, uint8_t blue);

#endif
