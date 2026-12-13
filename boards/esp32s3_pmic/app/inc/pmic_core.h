#ifndef PMIC_CORE_H
#define PMIC_CORE_H

#include <stdint.h>

typedef struct {
    float v48;
    float v5;
    float temperature;
    uint8_t v48_ok;
    uint8_t v5_ok;
    uint8_t temp_ok;
} pmic_measurements_t;

#define PMIC_FAULT_TEMP_INVALID   (1u << 0)
#define PMIC_FAULT_TEMP_HIGH      (1u << 1)
#define PMIC_FAULT_5V_RANGE       (1u << 2)
#define PMIC_FAULT_48V_RANGE      (1u << 3)
#define PMIC_FAULT_BMS_OFFLINE    (1u << 4)
#define PMIC_FAULT_BMS_ALARM      (1u << 5)
#define PMIC_FAULT_ADC            (1u << 6)
#define PMIC_FAULT_SAMPLE_STALE   (1u << 7)
#define PMIC_FAULT_ESTOP          (1u << 8)
#define PMIC_FAULT_OTA            (1u << 9)

#define PMIC_FAULT_TRIP_MASK (PMIC_FAULT_TEMP_INVALID | PMIC_FAULT_TEMP_HIGH | \
                              PMIC_FAULT_5V_RANGE | PMIC_FAULT_48V_RANGE |   \
                              PMIC_FAULT_BMS_OFFLINE | PMIC_FAULT_BMS_ALARM | \
                              PMIC_FAULT_ADC | PMIC_FAULT_SAMPLE_STALE | PMIC_FAULT_ESTOP | PMIC_FAULT_OTA)

#define PMIC_BMS_STALE_MS 3000u

int pmic_core_sample(pmic_measurements_t *measurements);
uint32_t pmic_core_faults(const pmic_measurements_t *measurements,
                          uint8_t bms_online, uint16_t bms_alarm,
                          uint32_t bms_age_ms, uint8_t check_48v);
uint8_t pmic_core_output_allowed(uint32_t faults);
void pmic_core_set_output(uint8_t enable);
uint8_t pmic_core_output_enabled(void);

#endif
