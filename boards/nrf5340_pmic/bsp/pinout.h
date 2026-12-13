#ifndef RPO_NRF5340_PINOUT_H
#define RPO_NRF5340_PINOUT_H

/* Altium_RPO optimization 2026-11-26, BMS-switch.schdoc, U2 E83-2G4M03S.
 * Plain numeric macros are shared with the devicetree preprocessor.
 * Module pads 34/35 have blank schematic names; GPIOs follow Ebyte's pin table.
 */
#define PMIC_BUTTON_PORT 0
#define PMIC_BUTTON_PIN 31 /* U2.5, P0_31, SW2, active high */
#define PMIC_POWER_EN_PORT 1
#define PMIC_POWER_EN_PIN 14 /* U2.7, P1_14, U52 EN/UVLO */
#define PMIC_CONTROL_PORT 1
#define PMIC_CONTROL_PIN 15 /* U2.17, P1_15, R63 -> Q2; polarity unverified */
#define PMIC_U15_PORT 0
#define PMIC_U15_PIN 29 /* U2.13, P0.29, U15.1; function unverified */
#define PMIC_U19_PORT 0
#define PMIC_U19_PIN 30 /* U2.14, P0.30, U19.1; function unverified */
#define PMIC_RGB_PORT 0
#define PMIC_RGB_PIN 9 /* U2.37, RGB, LED7 WS2812C DIN */
#define PMIC_I2C_SCL_PORT 1
#define PMIC_I2C_SCL_PIN 3 /* U2.34, SCL, U41/U42/CN6.3 */
#define PMIC_I2C_SDA_PORT 1
#define PMIC_I2C_SDA_PIN 2 /* U2.35, SDA, U41/U42/CN6.4 */
#define PMIC_BMS_RX_PORT 0
#define PMIC_BMS_RX_PIN 19 /* U2.41, BMS_RX, U35 RO (5 V risk) */
#define PMIC_BMS_TX_PORT 0
#define PMIC_BMS_TX_PIN 20 /* U2.44, BMS_TX, U35 DI */
#define PMIC_ADC1_PORT 0
#define PMIC_ADC1_PIN 5 /* U2.31, ADC1, R48/C48 */
#define PMIC_ADC1_AIN 1
#define PMIC_ADC2_PORT 0
#define PMIC_ADC2_PIN 6 /* U2.32, ADC2, R42/C59 */
#define PMIC_ADC2_AIN 2
#define PMIC_ADC_C_PORT 0
#define PMIC_ADC_C_PIN 27 /* U2.60, ADC_C, U37 INA180 OUT */
#define PMIC_ADC_C_AIN 6
/* U2.8 P0.04/AIN0 is wired to GND. Never configure it as an output. */
#define PMIC_GROUNDED_PORT 0
#define PMIC_GROUNDED_PIN 4

#endif
