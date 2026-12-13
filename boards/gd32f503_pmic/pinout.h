#ifndef __BOARD_PINOUT_H__
#define __BOARD_PINOUT_H__

#include "bsp.h"

/* RBE-PWR-BACKHUB (GD32F503), GD32F503RxOx (QFN64). */
#define BOARD_PIN_CHARGE_EN     BSP_PIN(1, 5)   /* PB5: SHP8808 /CE, active-low (10k pull-up) */
#define BOARD_PIN_CHARGE_STAT   BSP_PIN(1, 4)   /* PB4: SHP8808 STAT (open-drain, 1k pull-up + LED) */
#define BOARD_PIN_I2C_SCL       BSP_PIN(1, 8)   /* PB8: SCL */
#define BOARD_PIN_I2C_SDA       BSP_PIN(1, 9)   /* PB9: SDA */

#define BOARD_PIN_FAN           BSP_PIN(1, 14)  /* PB14: fan switch (Q7) */
#define BOARD_PIN_BAT_SW        BSP_PIN(0, 8)   /* PA8: 30VBAT switch */
#define BOARD_PIN_BAT_ID        BSP_PIN(0, 10)  /* PA10 (unconnected on GD32) */
#define BOARD_PIN_12V_EN        BSP_PIN(1, 13)  /* PB13 */
#define BOARD_PIN_12V_PG        BSP_PIN(3, 15)  /* PD15 */
#define BOARD_PIN_24V_EN        BSP_PIN(0, 11)  /* PA11: MX5014S EN; schematics shows it tied to VCC_24V, confirm before enabling */
#define BOARD_PIN_24V_PG        BSP_PIN(1, 15)  /* PB15 */

#define BOARD_PIN_ID_CHG        BSP_PIN(2, 6)   /* PC6 */
#define BOARD_PIN_ID_SBAT       BSP_PIN(2, 7)   /* PC7 */
#define BOARD_PIN_ID_MBAT       BSP_PIN(2, 9)   /* PC9 */
#define BOARD_PIN_DSG_DET       BSP_PIN(2, 8)   /* PC8 */

#define BOARD_PIN_USB_RST       BSP_PIN(1, 3)   /* PB3 */
#define BOARD_PIN_PWM_LED       BSP_PIN(4, 5)   /* PE5: PWM_MCU -> level shift -> LED */
#define BOARD_PIN_PWM           BSP_PIN(2, 12)  /* PC12: 5V-side PWM net (shared with U5.B1) */
#define BOARD_PIN_GPIO4         BSP_PIN(0, 12)  /* PA12: aux GPIO, 10k pull-down */

/* GD32 has no discrete RGB/battery LEDs. Keep the shared app paths building
 * by mapping them to unconnected pins; the GD32 monitor loop never uses them. */
#define BOARD_PIN_LED_R         BSP_PIN(4, 6)   /* PE6 (unused) */
#define BOARD_PIN_LED_G         BSP_PIN(4, 15)  /* PE15 (unused) */
#define BOARD_PIN_BAT_G         BSP_PIN(0, 15)  /* PA15 (unused) */
#define BOARD_PIN_BAT_R         BSP_PIN(4, 0)   /* PE0 (unused) */

#define OTA_MAX_SIZE            ((224U * 1024U) - 0x100U)
#define OTA_APP_ENTRY           0x08008000U

#endif /* __BOARD_PINOUT_H__ */
