#ifndef BOARD_ESP32S3_PINOUT_H
#define BOARD_ESP32S3_PINOUT_H

#define BOARD_PIN_UNASSIGNED (-1)

#define BOARD_PIN_DEBUG_UART_TX  43
#define BOARD_PIN_DEBUG_UART_RX  44

#define BOARD_PIN_BMS_UART_TX     1
#define BOARD_PIN_BMS_UART_RX     2

#define BOARD_PIN_HOST_UART_TX    3
#define BOARD_PIN_HOST_UART_RX    4

#define BOARD_PIN_I2C_SCL        11
#define BOARD_PIN_I2C_SDA        10

#define BOARD_PIN_ADC_5V          5
#define BOARD_PIN_ADC_48V         6
#define BOARD_PIN_ADC_CHG_I      BOARD_PIN_UNASSIGNED

#define BOARD_PIN_MOS_48V_EN     14
#define BOARD_PIN_CHG_EN         BOARD_PIN_UNASSIGNED
#define BOARD_PIN_ICTRL_PWM      BOARD_PIN_UNASSIGNED

#define BOARD_PIN_LED_R           7
#define BOARD_PIN_LED_G           8
#define BOARD_PIN_LED_B           9
#define BOARD_PIN_WS2812_DATA    18

#define BOARD_PIN_BUTTON_1       12
#define BOARD_PIN_BUTTON_2       13

#endif
