#include "bms_scud.h"

#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board_esp32s3.h"
#include "port_esp.h"

#define SCUD_HEAD        0xFEU
#define SCUD_TAIL        0xBBU
#define SCUD_CMD_USER    0x61U
#define SCUD_LEN_USER    30U
#define SCUD_CMD_SUMMARY 0x31U
#define SCUD_LEN_SUMMARY 39U
#define SCUD_TIMEOUT_MS  300U

static uint8_t s_user_raw[SCUD_LEN_USER];
static uint8_t s_summary_raw[SCUD_LEN_SUMMARY];
static uint8_t s_raw_valid;

int bms_scud_get_raw(uint8_t *buffer, size_t max, size_t *length)
{
    if (buffer == NULL || length == NULL || !s_raw_valid ||
        max < sizeof(s_user_raw) + sizeof(s_summary_raw)) {
        return -1;
    }

    memcpy(buffer, s_user_raw, sizeof(s_user_raw));
    memcpy(buffer + sizeof(s_user_raw), s_summary_raw, sizeof(s_summary_raw));
    *length = sizeof(s_user_raw) + sizeof(s_summary_raw);
    return 0;
}

static uint16_t crc16_ccitt(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0U;

    for (uint16_t i = 0; i < length; i++) {
        crc = (uint16_t)((crc >> 8) | (crc << 8));
        crc ^= data[i];
        crc ^= (uint16_t)((crc & 0xFFU) >> 4);
        crc ^= (uint16_t)((crc << 8) << 4);
        crc ^= (uint16_t)(((crc & 0xFFU) << 4) << 1);
    }

    return crc;
}

static uint16_t read_be16(const uint8_t *data, uint16_t offset)
{
    return (uint16_t)(((uint16_t)data[offset] << 8) | data[offset + 1]);
}

static int16_t read_be16s(const uint8_t *data, uint16_t offset)
{
    return (int16_t)read_be16(data, offset);
}

static int scud_send(uint8_t cmd)
{
    uint8_t body[3] = {cmd, 1U, 1U};
    uint16_t crc = crc16_ccitt(body, sizeof(body));
    uint8_t frame[8] = {
        SCUD_HEAD, SCUD_HEAD, cmd, 1U, 1U,
        (uint8_t)(crc >> 8), (uint8_t)(crc & 0xFFU), SCUD_TAIL,
    };

    return board_uart_write(BOARD_UART_BMS, frame, sizeof(frame)) == sizeof(frame) ? 0 : -1;
}

static int scud_read_frame(uint8_t expect_cmd, uint8_t expect_len, uint8_t *payload)
{
    enum {
        SCUD_WAIT_HEAD1,
        SCUD_WAIT_HEAD2,
        SCUD_WAIT_CMD,
        SCUD_WAIT_LEN,
        SCUD_WAIT_PAYLOAD,
        SCUD_WAIT_CRC_H,
        SCUD_WAIT_CRC_L,
        SCUD_WAIT_TAIL,
    } state = SCUD_WAIT_HEAD1;
    uint8_t cmd = 0U;
    uint8_t length = 0U;
    uint8_t crc_h = 0U;
    uint8_t crc_l = 0U;
    uint16_t offset = 0U;
    uint32_t start = port_esp_uptime_ms();

    while ((port_esp_uptime_ms() - start) < SCUD_TIMEOUT_MS) {
        uint8_t byte;

        if (board_uart_read(BOARD_UART_BMS, &byte, 1, 5) != 1) {
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }

        switch (state) {
        case SCUD_WAIT_HEAD1:
            if (byte == SCUD_HEAD) {
                state = SCUD_WAIT_HEAD2;
            }
            break;
        case SCUD_WAIT_HEAD2:
            state = (byte == SCUD_HEAD) ? SCUD_WAIT_CMD : SCUD_WAIT_HEAD1;
            break;
        case SCUD_WAIT_CMD:
            if (byte == expect_cmd) {
                cmd = byte;
                state = SCUD_WAIT_LEN;
            } else {
                state = (byte == SCUD_HEAD) ? SCUD_WAIT_CMD : SCUD_WAIT_HEAD1;
            }
            break;
        case SCUD_WAIT_LEN:
            length = byte;
            if (length != expect_len) {
                state = (byte == SCUD_HEAD) ? SCUD_WAIT_HEAD2 : SCUD_WAIT_HEAD1;
                break;
            }
            offset = 0U;
            state = (length == 0U) ? SCUD_WAIT_CRC_H : SCUD_WAIT_PAYLOAD;
            break;
        case SCUD_WAIT_PAYLOAD:
            payload[offset++] = byte;
            if (offset >= length) {
                state = SCUD_WAIT_CRC_H;
            }
            break;
        case SCUD_WAIT_CRC_H:
            crc_h = byte;
            state = SCUD_WAIT_CRC_L;
            break;
        case SCUD_WAIT_CRC_L:
            crc_l = byte;
            state = SCUD_WAIT_TAIL;
            break;
        case SCUD_WAIT_TAIL:
            if (cmd == expect_cmd && length == expect_len && byte == SCUD_TAIL) {
                uint8_t crc_buf[SCUD_LEN_SUMMARY + 2U];
                uint16_t crc;

                crc_buf[0] = cmd;
                crc_buf[1] = length;
                for (uint16_t i = 0; i < length; i++) {
                    crc_buf[i + 2U] = payload[i];
                }
                crc = crc16_ccitt(crc_buf, (uint16_t)(length + 2U));
                if (crc == (uint16_t)((crc_h << 8) | crc_l)) {
                    return 0;
                }
            }
            state = (byte == SCUD_HEAD) ? SCUD_WAIT_HEAD2 : SCUD_WAIT_HEAD1;
            break;
        default:
            state = SCUD_WAIT_HEAD1;
            break;
        }
    }

    return -1;
}

static int scud_query(uint8_t cmd, uint8_t length, uint8_t *payload)
{
    board_uart_flush(BOARD_UART_BMS);
    if (scud_send(cmd) != 0) {
        return -1;
    }
    return scud_read_frame(cmd, length, payload);
}

int bms_scud_poll(bms_status_t *status)
{
    uint8_t user[SCUD_LEN_USER];
    uint8_t summary[SCUD_LEN_SUMMARY];
    int16_t charge_ma;
    int16_t discharge_ma;
    int16_t temp1;
    int16_t temp2;

    if (scud_query(SCUD_CMD_USER, SCUD_LEN_USER, user) != 0 ||
        scud_query(SCUD_CMD_SUMMARY, SCUD_LEN_SUMMARY, summary) != 0) {
        s_raw_valid = 0u;
        return -1;
    }

    memcpy(s_user_raw, user, sizeof(s_user_raw));
    memcpy(s_summary_raw, summary, sizeof(s_summary_raw));
    s_raw_valid = 1u;

    status->pack_mv = read_be16(user, 10);
    if (status->pack_mv == 0U) {
        status->pack_mv = read_be16(user, 8);
    }

    charge_ma = read_be16s(user, 2);
    discharge_ma = read_be16s(user, 4);
    status->current_ma = (charge_ma > 0) ? charge_ma : -(int32_t)discharge_ma;

    status->cell_max_mv = read_be16(user, 12);
    status->cell_min_mv = read_be16(user, 16);
    status->cap_mah = read_be16(user, 20);
    status->remain_mah = read_be16(user, 22);
    status->soc = (uint8_t)read_be16(user, 24);
    status->cycles = read_be16(user, 26);
    status->bat_flag = read_be16(user, 0);

    status->cell_count = 13U;
    for (uint8_t i = 0; i < status->cell_count; i++) {
        status->cell_mv[i] = read_be16(summary, (uint16_t)(i * 2U));
    }

    temp1 = (int8_t)summary[27];
    temp2 = (int8_t)summary[28];
    status->temp_c = (int16_t)((temp1 > temp2) ? temp1 : temp2);
    status->sw_version = read_be16(summary, 32);
    status->hw_version = read_be16(summary, 34);
    status->alarm = read_be16(summary, 36);
    status->protect2 = summary[38];
    status->protect_status = status->alarm;
    status->soh = 0U;
    status->io_state = 0U;

    if (status->cell_max_mv == 0U || status->cell_min_mv == 0U) {
        status->cell_max_mv = status->cell_mv[0];
        status->cell_min_mv = status->cell_mv[0];
        for (uint8_t i = 1; i < status->cell_count; i++) {
            if (status->cell_mv[i] > status->cell_max_mv) {
                status->cell_max_mv = status->cell_mv[i];
            }
            if (status->cell_mv[i] < status->cell_min_mv) {
                status->cell_min_mv = status->cell_mv[i];
            }
        }
    }

    return 0;
}
