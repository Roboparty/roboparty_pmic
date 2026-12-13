#ifndef __APP_BOARD_H__
#define __APP_BOARD_H__

/*
 * Board capabilities, defined by each board's CMake.
 *
 *   PMIC_BOARD_HAS_UI              UI thread (OLED + key)
 *   PMIC_BOARD_HAS_OLED            OLED driver / OLED I2C
 *   PMIC_BOARD_HAS_SPI_FLASH       external SPI flash for OTA staging
 *   PMIC_BOARD_HAS_BMS             BMS driver + thread
 *   PMIC_BOARD_HAS_OTA             host OTA commands
 *   PMIC_BOARD_HAS_STATUS_LEDS     discrete status/battery LEDs (STM32 left)
 *   PMIC_BOARD_HAS_LED_STRIP       addressable LED strip
 *   PMIC_BOARD_LEGACY_LEFT         legacy left-board charge/host policy
 *   PMIC_BOARD_CHARGING_DISABLED   charging always off (GD32, until verified)
 *   PMIC_BOARD_CHARGE_EN_ACTIVE_LOW  /CE is active-low
 *
 * Shared code must use these instead of board names or legacy variant macros.
 */

#if defined(PMIC_BOARD_HAS_UI) && !defined(PMIC_BOARD_HAS_OLED)
#error "PMIC_BOARD_HAS_UI requires PMIC_BOARD_HAS_OLED on this hardware"
#endif

#endif /* __APP_BOARD_H__ */
