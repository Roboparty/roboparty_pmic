#ifndef BOARD_ESP32S3_H
#define BOARD_ESP32S3_H

#include <stddef.h>
#include <stdint.h>

#include "pinout.h"

typedef enum {
    BOARD_UART_DEBUG = 0,
    BOARD_UART_BMS,
    BOARD_UART_HOST,
} board_uart_port_t;

typedef enum {
    BOARD_PWM_LED_R = 0,
    BOARD_PWM_LED_G,
    BOARD_PWM_LED_B,
} board_pwm_channel_t;

void board_init(void);

int board_gpio_write(int pin, int level);
int board_gpio_read(int pin);

int board_adc_init(void);
int board_adc_read_mv(int pin);

int board_uart_init(board_uart_port_t port);
int board_uart_set_baud(board_uart_port_t port, uint32_t baud);
int board_uart_write(board_uart_port_t port, const uint8_t *data, size_t length);
int board_uart_read(board_uart_port_t port, uint8_t *data, size_t length, int timeout_ms);
void board_uart_flush(board_uart_port_t port);

int board_i2c_init(void);
int board_i2c_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t length);
int board_i2c_read(uint8_t address, uint8_t reg, uint8_t *data, size_t length);

int board_pwm_init(void);
int board_pwm_set(board_pwm_channel_t channel, uint32_t duty);
void board_rgb_set(uint8_t red, uint8_t green, uint8_t blue);

#endif
