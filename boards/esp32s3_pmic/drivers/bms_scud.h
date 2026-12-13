#ifndef PMIC_BMS_SCUD_H
#define PMIC_BMS_SCUD_H

#include <stddef.h>

#include "bms.h"

int bms_scud_poll(bms_status_t *status);
int bms_scud_get_raw(uint8_t *buffer, size_t max, size_t *length);

#endif
