#ifndef __APP_STATE_H__
#define __APP_STATE_H__

#include "app_types.h"
#include <rtthread.h>

extern env_secure_t *pEnvSecure;
extern env_secure_t g_env_secure;

extern float CHRG_I;
extern float CHRG_V;
extern float BAT_V;
extern float temp;

/* GD32 rail telemetry. */
extern float MAIN_V;
extern float RAIL_12V;
extern float RAIL_5V;
extern float RAIL_3V3;

extern uint16_t CHRG_PWR;
extern uint32_t CH224_I2C_ERR;

extern uint8_t PWR_12V_EN;
extern uint8_t PWR_24V_EN;
extern uint8_t PWR_12V_PG;
extern uint8_t PWR_24V_PG;

extern uint16_t BmsSoc[1];
extern uint16_t BmsSoh[1];

extern uint8_t BAT_INST;
extern uint8_t IR_REC;
extern uint8_t BMS_COM_ERR;
extern uint8_t CHRG_FULL;
extern uint8_t CLEAN_EXCP;

extern rt_mutex_t g_state_lock;

void app_state_init(void);
void app_state_lock(void);
void app_state_unlock(void);

#endif /* __APP_STATE_H__ */
