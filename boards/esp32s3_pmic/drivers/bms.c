#include "bms.h"

#include <string.h>

#include "board_esp32s3.h"
#include "port_esp.h"

#include "bms_scud.h"
#include "bms_tws.h"

static bms_status_t s_status;

int bms_init(void)
{
    memset(&s_status, 0, sizeof(s_status));
    (void)board_uart_set_baud(BOARD_UART_BMS, CONFIG_BMS_BAUD_RATE);
    board_uart_flush(BOARD_UART_BMS);
    return 0;
}

int bms_poll(void)
{
    bms_status_t next;
    int result;

    memset(&next, 0, sizeof(next));

#if CONFIG_BMS_PROTOCOL_TWS485
    result = bms_tws_poll(&next);
#else
    result = bms_scud_poll(&next);
#endif

    if (result == 0) {
        next.online = true;
        next.updated_ms = port_esp_uptime_ms();
        s_status = next;
    } else {
        s_status.online = false;
    }

    return result;
}

void bms_get_status(bms_status_t *status)
{
    if (status != NULL) {
        *status = s_status;
    }
}

int bms_get_raw(uint8_t *buffer, size_t max, size_t *length)
{
#if CONFIG_BMS_PROTOCOL_TWS485
    return bms_tws_get_raw(buffer, max, length);
#else
    return bms_scud_get_raw(buffer, max, length);
#endif
}
