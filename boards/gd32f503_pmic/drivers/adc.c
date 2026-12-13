#include "bsp.h"
#include "gd32f50x_adc.h"
#include "gd32f50x_rcu.h"

/* GD32 ADC0 channels:
 *   PB0 -> IN8  (ADC_48V)
 *   PC0 -> IN10 (ADC_5V0)
 *   PC1 -> IN11 (ADC_3V3)
 *   PC2 -> IN12 (ADC_CHG)
 *   PC4 -> IN14 (ADC_30V)
 *   PC5 -> IN15 (ADC_12V_IN)
 * NTC (PB11) is ADC1_IN17, read separately.
 */
static const uint8_t adc0_channels[BSP_ADC_COUNT] = { 8U, 10U, 11U, 12U, 14U, 15U };

volatile uint16_t bsp_adc_values[BSP_ADC_COUNT];

void bsp_adc_init(void)
{
    rcu_periph_clock_enable(RCU_ADC0);
    rcu_adc_clock_config(RCU_CKADC_CKAPB2_DIV6);
    adc_sync_mode_config(ADC_MODE_FREE);
    adc_data_alignment_config(ADC0, ADC_DATAALIGN_RIGHT);
    adc_channel_length_config(ADC0, ADC_ROUTINE_CHANNEL, 1U);
    adc_external_trigger_config(ADC0, ADC_ROUTINE_CHANNEL, EXTERNAL_TRIGGER_DISABLE);
    adc_enable(ADC0);
    bsp_delay_ms(1);
}

int bsp_adc_start(void)
{
    for (uint8_t i = 0; i < BSP_ADC_COUNT; ++i)
    {
        uint32_t timeout = 100000U;
        adc_flag_clear(ADC0, ADC_FLAG_EORC);
        adc_routine_channel_config(ADC0, 0U, adc0_channels[i], ADC_SAMPLETIME_55POINT5);
        adc_software_trigger_enable(ADC0, ADC_ROUTINE_CHANNEL);
        while (adc_flag_get(ADC0, ADC_FLAG_EORC) == RESET && --timeout != 0U)
        {
        }
        if (timeout == 0U) return -1;
        bsp_adc_values[i] = adc_routine_data_read(ADC0);
    }
    bsp_adc_complete();
    return 0;
}

void bsp_adc_stop(void)
{
}

void bsp_ntc_init(void)
{
    rcu_periph_clock_enable(RCU_ADC1);
    rcu_adc_clock_config(RCU_CKADC_CKAPB2_DIV6);
    adc_sync_mode_config(ADC_MODE_FREE);
    adc_data_alignment_config(ADC1, ADC_DATAALIGN_RIGHT);
    adc_channel_length_config(ADC1, ADC_ROUTINE_CHANNEL, 1U);
    adc_external_trigger_config(ADC1, ADC_ROUTINE_CHANNEL, EXTERNAL_TRIGGER_DISABLE);
    adc_enable(ADC1);
    bsp_delay_ms(1);
}

int bsp_ntc_read(uint16_t *raw)
{
    uint32_t timeout = 100000U;

    if (raw == 0)
        return -1;

    adc_flag_clear(ADC1, ADC_FLAG_EORC);
    adc_routine_channel_config(ADC1, 0U, 17U, ADC_SAMPLETIME_55POINT5);
    adc_software_trigger_enable(ADC1, ADC_ROUTINE_CHANNEL);
    while (adc_flag_get(ADC1, ADC_FLAG_EORC) == RESET && --timeout != 0U)
    {
    }
    if (timeout == 0U)
        return -2;

    *raw = adc_routine_data_read(ADC1);
    return 0;
}
