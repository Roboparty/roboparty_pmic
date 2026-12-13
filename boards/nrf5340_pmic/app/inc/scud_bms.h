#ifndef RPO_SCUD_BMS_H
#define RPO_SCUD_BMS_H

#include <stddef.h>
#include <stdint.h>

#define SCUD_BMS_HEAD 0xFEU
#define SCUD_BMS_TAIL 0xBBU
#define SCUD_BMS_QUERY_LEN 8U
#define SCUD_BMS_MAX_BODY 64U
#define SCUD_BMS_0X31_LEN 38U
#define SCUD_BMS_0X31_USED 11U

struct scud_bms_sample {
    uint16_t voltage_mv;
    int16_t current_ma;
    int16_t temperature_c10;
    uint8_t soc;
    uint32_t protect_status;
};

/* CRC-16/XMODEM, matching the GD32 reference implementation. */
static inline uint16_t scud_bms_crc16_update(uint16_t crc, const uint8_t *data,
                                             size_t length)
{
    while (length-- != 0U) {
        crc = (uint16_t)((crc >> 8) | (crc << 8));
        crc ^= (uint16_t)*data++;
        crc ^= (uint16_t)((crc & 0xFFU) >> 4);
        crc ^= (uint16_t)((uint32_t)crc << 12);
        crc ^= (uint16_t)((uint32_t)(crc & 0xFFU) << 5);
    }
    return crc;
}

static inline uint16_t scud_bms_crc16(const uint8_t *data, size_t length)
{
    return scud_bms_crc16_update(0U, data, length);
}

/* Build the 8-byte query used by the GD32 reference: FE FE cmd 01 01 crc BB. */
static inline void scud_bms_build_query(uint8_t command, uint8_t frame[SCUD_BMS_QUERY_LEN])
{
    frame[0] = SCUD_BMS_HEAD;
    frame[1] = SCUD_BMS_HEAD;
    frame[2] = command;
    frame[3] = 1U;
    frame[4] = 1U;
    frame[5] = 0U;
    frame[6] = 0U;
    frame[7] = SCUD_BMS_TAIL;

    const uint16_t value = scud_bms_crc16(&frame[2], 3U);
    frame[5] = (uint8_t)(value >> 8);
    frame[6] = (uint8_t)(value & 0xFFU);
}

/* Build a complete response-shaped frame; returns the total frame length. */
static inline size_t scud_bms_build_frame(uint8_t command, const uint8_t *body,
                                          uint8_t length, uint8_t *frame)
{
    uint8_t header[2] = {command, length};
    uint16_t crc = scud_bms_crc16(header, sizeof(header));

    frame[0] = SCUD_BMS_HEAD;
    frame[1] = SCUD_BMS_HEAD;
    frame[2] = command;
    frame[3] = length;
    for (uint8_t i = 0U; i < length; ++i) {
        frame[4U + i] = body[i];
    }
    crc = scud_bms_crc16_update(crc, body, length);
    frame[4U + length] = (uint8_t)(crc >> 8);
    frame[5U + length] = (uint8_t)(crc & 0xFFU);
    frame[6U + length] = SCUD_BMS_TAIL;
    return (size_t)length + 7U;
}

/* Validate a complete response frame: FE FE cmd len body crc_hi crc_lo BB. */
static inline int scud_bms_frame_valid(const uint8_t *frame, size_t length){
    uint16_t crc;

    if (length < 7U || frame[0] != SCUD_BMS_HEAD || frame[1] != SCUD_BMS_HEAD ||
        frame[length - 1U] != SCUD_BMS_TAIL) {
        return 0;
    }
    if ((size_t)frame[3] + 7U != length) {
        return 0;
    }
    crc = (uint16_t)(((uint16_t)frame[length - 3U] << 8) | frame[length - 2U]);
    return crc == scud_bms_crc16(&frame[2], length - 5U);
}

/* Decode the first 11 bytes of a 0x31 response body. */
static inline int scud_bms_decode_0x31(uint8_t command, uint8_t length,
                                        const uint8_t *body,
                                        struct scud_bms_sample *sample)
{
    if (command != 0x31U || length < SCUD_BMS_0X31_USED) {
        return -1;
    }
    sample->voltage_mv = (uint16_t)(((uint16_t)body[0] << 8) | body[1]);
    sample->current_ma = (int16_t)(((uint16_t)body[2] << 8) | body[3]);
    sample->temperature_c10 = (int16_t)(((uint16_t)body[4] << 8) | body[5]);
    sample->soc = body[6];
    sample->protect_status = ((uint32_t)body[7] << 24) |
                             ((uint32_t)body[8] << 16) |
                             ((uint32_t)body[9] << 8) | body[10];
    return 0;
}

enum scud_bms_parser_state {
    SCUD_BMS_WAIT_HEAD1 = 0,
    SCUD_BMS_WAIT_HEAD2,
    SCUD_BMS_WAIT_COMMAND,
    SCUD_BMS_WAIT_LENGTH,
    SCUD_BMS_WAIT_BODY,
    SCUD_BMS_WAIT_CRC_HI,
    SCUD_BMS_WAIT_CRC_LO,
    SCUD_BMS_WAIT_TAIL,
};

struct scud_bms_parser {
    uint8_t state;
    uint8_t command;
    uint8_t length;
    uint8_t index;
    uint8_t crc_hi;
    uint8_t crc_lo;
    uint8_t body[SCUD_BMS_MAX_BODY];
};

static inline void scud_bms_parser_reset(struct scud_bms_parser *parser)
{
    parser->state = SCUD_BMS_WAIT_HEAD1;
    parser->command = 0U;
    parser->length = 0U;
    parser->index = 0U;
    parser->crc_hi = 0U;
    parser->crc_lo = 0U;
}

/* Feed one byte. Returns 1 when a CRC-valid frame (including tail) is complete. */
static inline int scud_bms_parser_feed(struct scud_bms_parser *parser, uint8_t byte)
{
    switch (parser->state) {
    case SCUD_BMS_WAIT_HEAD1:
        if (byte == SCUD_BMS_HEAD) {
            parser->state = SCUD_BMS_WAIT_HEAD2;
        }
        break;
    case SCUD_BMS_WAIT_HEAD2:
        parser->state = byte == SCUD_BMS_HEAD ? SCUD_BMS_WAIT_COMMAND
                                              : SCUD_BMS_WAIT_HEAD1;
        break;
    case SCUD_BMS_WAIT_COMMAND:
        parser->command = byte;
        parser->state = SCUD_BMS_WAIT_LENGTH;
        break;
    case SCUD_BMS_WAIT_LENGTH:
        if (byte > SCUD_BMS_MAX_BODY) {
            parser->state = SCUD_BMS_WAIT_HEAD1;
        } else {
            parser->length = byte;
            parser->index = 0U;
            parser->state = byte == 0U ? SCUD_BMS_WAIT_CRC_HI
                                       : SCUD_BMS_WAIT_BODY;
        }
        break;
    case SCUD_BMS_WAIT_BODY:
        parser->body[parser->index++] = byte;
        if (parser->index == parser->length) {
            parser->state = SCUD_BMS_WAIT_CRC_HI;
        }
        break;
    case SCUD_BMS_WAIT_CRC_HI:
        parser->crc_hi = byte;
        parser->state = SCUD_BMS_WAIT_CRC_LO;
        break;
    case SCUD_BMS_WAIT_CRC_LO: {
        uint8_t header[2] = {parser->command, parser->length};
        uint16_t crc = scud_bms_crc16(header, sizeof(header));

        parser->crc_lo = byte;
        crc = scud_bms_crc16_update(crc, parser->body, parser->length);
        if (crc == (uint16_t)(((uint16_t)parser->crc_hi << 8) | parser->crc_lo)) {
            parser->state = SCUD_BMS_WAIT_TAIL;
        } else {
            parser->state = SCUD_BMS_WAIT_HEAD1;
        }
        break;
    }
    case SCUD_BMS_WAIT_TAIL:
        parser->state = SCUD_BMS_WAIT_HEAD1;
        if (byte == SCUD_BMS_TAIL) {
            return 1;
        }
        break;
    default:
        parser->state = SCUD_BMS_WAIT_HEAD1;
        break;
    }
    return 0;
}

#endif
