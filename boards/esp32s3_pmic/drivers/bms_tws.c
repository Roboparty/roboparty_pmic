#include "bms_tws.h"

#include <string.h>

#include "board_esp32s3.h"
#include "tws_bms.h"

#define TWS_SLAVE_ADDR   0x01U
#define TWS_START_REG    REG_EMS_WORK_STATE
#define TWS_REG_COUNT    46U
#define TWS_TIMEOUT_MS   300U

static uint8_t s_raw[3U + 2U * TWS_REG_COUNT + 2U];
static uint8_t s_raw_valid;

int bms_tws_get_raw(uint8_t *buffer, size_t max, size_t *length)
{
    if (buffer == NULL || length == NULL || !s_raw_valid || max < sizeof(s_raw)) {
        return -1;
    }

    memcpy(buffer, s_raw, sizeof(s_raw));
    *length = sizeof(s_raw);
    return 0;
}

static uint16_t modbus_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFU;

    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (uint8_t bit = 0; bit < 8U; bit++) {
            if (crc & 1U) {
                crc = (uint16_t)((crc >> 1) ^ 0xA001U);
            } else {
                crc >>= 1;
            }
        }
    }

    return crc;
}

static uint16_t tws_u16(const uint8_t *buffer, uint16_t register_index)
{
    size_t offset = 3U + (size_t)register_index * 2U;

    return (uint16_t)(((uint16_t)buffer[offset] << 8) | buffer[offset + 1U]);
}

static uint32_t tws_u32(const uint8_t *buffer, uint16_t register_index)
{
    return ((uint32_t)tws_u16(buffer, register_index) << 16) |
           tws_u16(buffer, (uint16_t)(register_index + 1U));
}

int bms_tws_poll(bms_status_t *status)
{
    uint8_t request[8];
    uint8_t response[3U + 2U * TWS_REG_COUNT + 2U];
    uint16_t crc;
    uint16_t protect;
    uint16_t io_state;
    uint16_t max_cell_temp;
    uint16_t bms_temp;
    int received;

    s_raw_valid = 0u;
    request[0] = TWS_SLAVE_ADDR;
    request[1] = 0x03U;
    request[2] = (uint8_t)(TWS_START_REG >> 8);
    request[3] = (uint8_t)(TWS_START_REG & 0xFFU);
    request[4] = (uint8_t)(TWS_REG_COUNT >> 8);
    request[5] = (uint8_t)(TWS_REG_COUNT & 0xFFU);
    crc = modbus_crc16(request, 6);
    request[6] = (uint8_t)(crc & 0xFFU);
    request[7] = (uint8_t)(crc >> 8);

    board_uart_flush(BOARD_UART_BMS);
    if (board_uart_write(BOARD_UART_BMS, request, sizeof(request)) != sizeof(request)) {
        return -1;
    }

    received = board_uart_read(BOARD_UART_BMS, response, sizeof(response), TWS_TIMEOUT_MS);
    if (received != (int)sizeof(response)) {
        return -1;
    }
    if (response[0] != TWS_SLAVE_ADDR || response[1] != 0x03U ||
        response[2] != (uint8_t)(2U * TWS_REG_COUNT)) {
        return -1;
    }

    crc = modbus_crc16(response, sizeof(response) - 2U);
    if (response[sizeof(response) - 2U] != (uint8_t)(crc & 0xFFU) ||
        response[sizeof(response) - 1U] != (uint8_t)(crc >> 8)) {
        return -1;
    }

    status->pack_mv = (uint16_t)(tws_u32(response, REG_BAT_VOLTAGE - TWS_START_REG) & 0xFFFFU);
    status->current_ma = (int32_t)tws_u32(response, REG_CURRENT - TWS_START_REG);
    status->cell_max_mv = tws_u16(response, REG_MAX_CELL_VOL - TWS_START_REG);
    status->cell_min_mv = tws_u16(response, REG_MIN_CELL_VOL - TWS_START_REG);

    max_cell_temp = tws_u16(response, REG_MAX_CELL_TEMP - TWS_START_REG);
    bms_temp = tws_u16(response, REG_MAX_BMS_BOARD_TEMP - TWS_START_REG);
    status->temp_c = (int16_t)(((max_cell_temp > bms_temp) ? max_cell_temp : bms_temp) - 40U);

    protect = (uint16_t)(tws_u32(response, REG_PROTECT_STATUS - TWS_START_REG) & 0xFFFFU);
    io_state = (uint16_t)(tws_u32(response, REG_IO_STATUS - TWS_START_REG) & 0xFFFFU);
    status->protect_status = tws_u32(response, REG_PROTECT_STATUS - TWS_START_REG);
    status->protect2 = 0U;
    status->alarm = protect;
    status->bat_flag = io_state;
    status->io_state = io_state;

    status->sw_version = tws_u16(response, REG_BCU_SW_VERSION - TWS_START_REG);
    status->hw_version = tws_u16(response, REG_BCU_HD_VERSION - TWS_START_REG);
    status->soc = (uint8_t)tws_u16(response, REG_BMS_SOC - TWS_START_REG);
    status->soh = (uint8_t)tws_u16(response, REG_BMS_SOH - TWS_START_REG);
    status->remain_mah = (uint16_t)(tws_u32(response, REG_REMAIN_CAPACITY - TWS_START_REG) & 0xFFFFU);
    status->cap_mah = status->remain_mah;
    status->cycles = (uint16_t)(tws_u32(response, REG_CYCLES - TWS_START_REG) & 0xFFFFU);
    status->cell_count = 0U;
    memcpy(s_raw, response, sizeof(s_raw));
    s_raw_valid = 1u;

    return 0;
}
