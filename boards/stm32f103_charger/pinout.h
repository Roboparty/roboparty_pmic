#ifndef __BOARD_PINOUT_H__
#define __BOARD_PINOUT_H__

#include "bsp.h"

/* RBE-PWR-140WCHG V1.0 charger board (STM32F103C8T6).
 * Sheet: techreport/SCH_Schematic2_1_2026-12-11.pdf, "STM32核心".
 *
 * MCU pin map:
 *   PA0 I_IN   PA1 U_BAT   PA2 U_IN          (ADC1_IN0/1/2)
 *   PA3 ICTRL (TIM2_CH4 -> R38/R34/C30)      PA4 buzzer
 *   PA5 KEY1   PA6 RGB_B   PA7 RGB_R   PB0 RGB_G
 *   PB1 OLED_SCL  PB2 OLED_SDA
 *   PB3 EN (R48 1k)  PB4 BATINS
 *   PB6 IR_REC  PB7 IR_EM
 *   PB8 SCL     PB9 SDA (CH224/TMP100/OLED bus)
 *   PB10 USART3_TX  PB11 USART3_RX (host console)
 *   PB12 FLASH_CE  PB13 SPI_CLK  PB14 SPI_MISO  PB15 SPI_MOSI
 *   PA8 FAN (TIM1_CH1)
 *   PA9 USART1_TX  PA10 USART1_RX (MAX13487 485 battery link)
 *   PA13 SWDIO  PA14 SWCLK
 */
#define BOARD_PIN_CHARGE_EN     BSP_PIN(1, 3)   /* PB3 -> R48 1k -> EN */
#define BOARD_PIN_BUZZER        BSP_PIN(0, 4)   /* PA4 */
#define BOARD_PIN_KEY1          BSP_PIN(0, 5)   /* PA5 */
#define BOARD_PIN_BAT_INST      BSP_PIN(1, 4)   /* PB4 BATINS */
#define BOARD_PIN_IR_REC        BSP_PIN(1, 6)   /* PB6 */
#define BOARD_PIN_IR_EM         BSP_PIN(1, 7)   /* PB7 */
#define BOARD_PIN_OLED_SCL      BSP_PIN(1, 1)   /* PB1 */
#define BOARD_PIN_OLED_SDA      BSP_PIN(1, 2)   /* PB2 */
#define BOARD_PIN_SPI_CS        BSP_PIN(1, 12)  /* PB12 FLASH_CE */

#define BOARD_PIN_I2C_SCL       BSP_PIN(1, 8)   /* PB8 */
#define BOARD_PIN_I2C_SDA       BSP_PIN(1, 9)   /* PB9 */

#define OTA_MAX_SIZE            (59U * 1024U)
#define OTA_APP_ENTRY           0x08001000U

#endif /* __BOARD_PINOUT_H__ */
