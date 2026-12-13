#ifndef PMIC_BMS_H
#define PMIC_BMS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool online;
    uint32_t updated_ms;
    uint16_t pack_mv;
    int32_t current_ma;
    int16_t temp_c;
    uint16_t cell_max_mv;
    uint16_t cell_min_mv;
    uint16_t cell_mv[13];
    uint8_t cell_count;
    uint8_t soc;
    uint8_t soh;
    uint16_t cycles;
    uint16_t alarm;
    uint16_t protect2;
    uint16_t bat_flag;
    uint16_t sw_version;
    uint16_t hw_version;
    uint16_t remain_mah;
    uint16_t cap_mah;
    uint32_t protect_status;
    uint32_t io_state;
} bms_status_t;

int bms_init(void);
int bms_poll(void);
void bms_get_status(bms_status_t *status);
int bms_get_raw(uint8_t *buffer, size_t max, size_t *length);

#endif
