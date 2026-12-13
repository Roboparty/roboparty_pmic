#ifndef __APP_CHARGE_POLICY_H__
#define __APP_CHARGE_POLICY_H__

#include <stdint.h>

/* ADC front-end constants. Boards with different dividers/reference must
 * override these before including this header. */
#ifndef APP_ADC_VREF_V
#define APP_ADC_VREF_V 3.3f
#endif
#ifndef APP_ADC_FULL_SCALE
#define APP_ADC_FULL_SCALE 4095.0f
#endif
#ifndef APP_ADC_RATIO_CHRG_I
#define APP_ADC_RATIO_CHRG_I 0.4536f
#endif
#ifndef APP_ADC_RATIO_BAT_V
#define APP_ADC_RATIO_BAT_V 0.0449f
#endif
#ifndef APP_ADC_RATIO_CHRG_V
#define APP_ADC_RATIO_CHRG_V 0.0909f
#endif

/* RBE-PWR-BACKHUB (GD32F503) divider ratios, from sheets "ADC" (POWER p.5) and
 * "ADC" (SIG p.4). Each is R_bottom / (R_top + R_bottom):
 *   48V   : 523k  / 30.1k  -> 0.05442
 *   CHG   : 523k  / 30.1k  -> 0.05442   (48 V charger input, not the pack)
 *   30V   : 243k  / 30.1k  -> 0.11022   (range ends at 29.94 V: a full 8S
 *                                        pack saturates the ADC and the 3.6 V
 *                                        zener starts conducting near 32.7 V)
 *   12V_IN: 90.9k / 30.1k  -> 0.24876
 *   5V0   : 19.6k / 30.1k  -> 0.60563
 *   3V3   : 3.01k / 30.1k  -> 0.90906
 * If R116 is changed to 277k (the value that actually gives 3.3 V at 33.7 V),
 * override APP_ADC_GD32_RATIO_30V with 0.0980f. */
#ifndef APP_ADC_GD32_RATIO_48V
#define APP_ADC_GD32_RATIO_48V 0.0544f
#endif
#ifndef APP_ADC_GD32_RATIO_CHG
#define APP_ADC_GD32_RATIO_CHG 0.0544f
#endif
#ifndef APP_ADC_GD32_RATIO_30V
#define APP_ADC_GD32_RATIO_30V 0.1102f
#endif
#ifndef APP_ADC_GD32_RATIO_12V
#define APP_ADC_GD32_RATIO_12V 0.2488f
#endif
#ifndef APP_ADC_GD32_RATIO_5V0
#define APP_ADC_GD32_RATIO_5V0 0.6056f
#endif
#ifndef APP_ADC_GD32_RATIO_3V3
#define APP_ADC_GD32_RATIO_3V3 0.9091f
#endif

static inline float app_adc_to_value(uint16_t raw, float ratio)
{
    return (float)raw / APP_ADC_FULL_SCALE * APP_ADC_VREF_V / ratio;
}

static inline uint8_t app_adc_ratio_valid(float ratio)
{
    return ratio > 0.0f && ratio <= 1.0f;
}

/* Reject a misconfigured ADC front-end before any charge decision. */
static inline uint8_t app_charge_hw_config_valid(void)
{
    return app_adc_ratio_valid(APP_ADC_RATIO_CHRG_I) &&
           app_adc_ratio_valid(APP_ADC_RATIO_BAT_V) &&
           app_adc_ratio_valid(APP_ADC_RATIO_CHRG_V) &&
           app_adc_ratio_valid(APP_ADC_GD32_RATIO_48V) &&
           app_adc_ratio_valid(APP_ADC_GD32_RATIO_CHG) &&
           app_adc_ratio_valid(APP_ADC_GD32_RATIO_30V) &&
           app_adc_ratio_valid(APP_ADC_GD32_RATIO_12V) &&
           app_adc_ratio_valid(APP_ADC_GD32_RATIO_5V0) &&
           app_adc_ratio_valid(APP_ADC_GD32_RATIO_3V3);
}

static inline uint8_t app_charge_temperature_valid(float temperature)
{
    /* Preserve the GD32 -40 C guard; bounded comparisons also reject NaN/Inf. */
    return temperature >= -40.0f && temperature <= 125.0f;
}

static inline uint8_t app_charge_temperature_ready(float temperature)
{
    return app_charge_temperature_valid(temperature) && temperature < 80.0f;
}

static inline uint8_t app_left_charge_ready(float input_v, float battery_v,
                                            float charge_i, float temperature,
                                            float adapter_current, uint8_t valid_samples,
                                            uint8_t exception)
{
    return valid_samples >= 3U && exception == 0U &&
           input_v >= 16.0f && input_v < 32.0f &&
           battery_v < 55.0f && charge_i < 6.0f &&
           app_charge_temperature_ready(temperature) &&
           adapter_current > 0.0f;
}

static inline uint8_t app_left_charge_led(float battery_v, uint8_t charge_enabled)
{
    if (!charge_enabled)
    {
        return 0U;
    }
    return battery_v >= 54.0f ? 2U : 1U; /* 1: PA5 green, 2: PA4 red */
}

static inline uint8_t app_left_battery_led(float pa1_v, uint8_t sample_valid)
{
    if (!sample_valid)
    {
        return 0U;
    }
    if (pa1_v >= 1.39f && pa1_v <= 1.50f)
    {
        return 1U; /* PA6 */
    }
    if (pa1_v >= 1.21f && pa1_v < 1.39f)
    {
        return 2U; /* PA7 */
    }
    return 0U;
}

#endif /* __APP_CHARGE_POLICY_H__ */
