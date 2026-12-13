#ifndef PMIC_BMS_TWS_H
#define PMIC_BMS_TWS_H

#include <stddef.h>

#include "bms.h"

int bms_tws_poll(bms_status_t *status);
int bms_tws_get_raw(uint8_t *buffer, size_t max, size_t *length);

#endif
