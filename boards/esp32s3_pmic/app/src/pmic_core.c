#include "pmic_core.h"

#include <string.h>

#include "board_esp32s3.h"

#define PMIC_TMP112_ADDR 0x48u
#define PMIC_TMP112_REG_TEMP 0x00u

#define PMIC_ADC_5V_SCALE (50.0f / 20.0f)
#define PMIC_ADC_48V_SCALE (1062.0f / 62.0f)

#define PMIC_5V_MIN 4.5f
#define PMIC_5V_MAX 5.5f
#define PMIC_48V_MIN 30.0f
#define PMIC_48V_MAX 60.0f
#define PMIC_TEMP_MIN (-40.0f)
#define PMIC_TEMP_MAX 125.0f
#define PMIC_TEMP_HIGH 80.0f

static uint8_t s_output_enabled;

static int pmic_read_temperature(float *temperature)
{
    uint8_t raw[2];
    int16_t value;

    if (board_i2c_read(PMIC_TMP112_ADDR, PMIC_TMP112_REG_TEMP, raw, sizeof(raw)) != 0) {
        return -1;
    }

    value = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
    *temperature = (float)(value >> 4) * 0.0625f;
    return 0;
}

int pmic_core_sample(pmic_measurements_t *measurements)
{
    int millivolts;

    if (measurements == NULL) {
        return -1;
    }

    memset(measurements, 0, sizeof(*measurements));

    millivolts = board_adc_read_mv(BOARD_PIN_ADC_5V);
    if (millivolts >= 0) {
        measurements->v5 = ((float)millivolts / 1000.0f) * PMIC_ADC_5V_SCALE;
        measurements->v5_ok = 1u;
    }

    millivolts = board_adc_read_mv(BOARD_PIN_ADC_48V);
    if (millivolts >= 0) {
        measurements->v48 = ((float)millivolts / 1000.0f) * PMIC_ADC_48V_SCALE;
        measurements->v48_ok = 1u;
    }

    if (pmic_read_temperature(&measurements->temperature) == 0) {
        measurements->temp_ok = 1u;
    }

    return (measurements->v48_ok && measurements->v5_ok && measurements->temp_ok) ? 0 : -1;
}

uint32_t pmic_core_faults(const pmic_measurements_t *measurements,
                          uint8_t bms_online, uint16_t bms_alarm,
                          uint32_t bms_age_ms, uint8_t output_enabled)
{
    uint32_t faults = 0u;

    if (measurements == NULL) {
        return PMIC_FAULT_ADC;
    }

    if (!measurements->temp_ok) {
        faults |= PMIC_FAULT_TEMP_INVALID;
    } else if (measurements->temperature < PMIC_TEMP_MIN ||
               measurements->temperature > PMIC_TEMP_MAX) {
        faults |= PMIC_FAULT_TEMP_INVALID;
    } else if (measurements->temperature >= PMIC_TEMP_HIGH) {
        faults |= PMIC_FAULT_TEMP_HIGH;
    }

    if (!measurements->v5_ok || !measurements->v48_ok) {
        faults |= PMIC_FAULT_ADC;
    }

    if (measurements->v5_ok &&
        (measurements->v5 < PMIC_5V_MIN || measurements->v5 > PMIC_5V_MAX)) {
        faults |= PMIC_FAULT_5V_RANGE;
    }

    if (measurements->v48_ok && output_enabled &&
        (measurements->v48 < PMIC_48V_MIN || measurements->v48 > PMIC_48V_MAX)) {
        faults |= PMIC_FAULT_48V_RANGE;
    }

    if (!bms_online || bms_age_ms > PMIC_BMS_STALE_MS) {
        faults |= PMIC_FAULT_BMS_OFFLINE;
    } else if (bms_alarm != 0u) {
        faults |= PMIC_FAULT_BMS_ALARM;
    }

    return faults;
}

uint8_t pmic_core_output_allowed(uint32_t faults)
{
    return (faults & PMIC_FAULT_TRIP_MASK) == 0u ? 1u : 0u;
}

void pmic_core_set_output(uint8_t enable)
{
    s_output_enabled = enable ? 1u : 0u;
    (void)board_gpio_write(BOARD_PIN_MOS_48V_EN, s_output_enabled);
}

uint8_t pmic_core_output_enabled(void)
{
    return s_output_enabled;
}
