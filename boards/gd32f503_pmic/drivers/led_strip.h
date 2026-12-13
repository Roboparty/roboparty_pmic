#ifndef __LED_STRIP_H__
#define __LED_STRIP_H__

#include <stdint.h>

/* Capability interface: a board either links a real strip driver or the
 * null implementation. The application never talks to the LED hardware
 * directly. */
void led_strip_init(void);
void led_strip_set_all(uint8_t r, uint8_t g, uint8_t b);
void led_strip_set_pixel(uint16_t index, uint8_t r, uint8_t g, uint8_t b);
void led_strip_show(void);

#endif /* __LED_STRIP_H__ */
