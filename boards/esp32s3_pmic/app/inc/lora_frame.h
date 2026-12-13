#ifndef LORA_FRAME_H
#define LORA_FRAME_H

#include <stddef.h>
#include <stdint.h>

#define LORA_FRAME_MAX 64u
#define LORA_FRAME_HEADER_LEN 10u
#define LORA_FRAME_MIC_LEN 8u
#define LORA_FRAME_MAX_PAYLOAD (LORA_FRAME_MAX - LORA_FRAME_HEADER_LEN - LORA_FRAME_MIC_LEN)

#define LORA_FRAME_MAGIC0 'R'
#define LORA_FRAME_MAGIC1 'P'
#define LORA_FRAME_VERSION 3u
#define LORA_FRAME_TYPE_ESTOP 1u
#define LORA_FRAME_TYPE_ACK 2u
#define LORA_FRAME_TYPE_TEXT 3u
#define LORA_FRAME_TYPE_STATUS 4u
#define LORA_FRAME_TYPE_DATA 5u
#define LORA_FRAME_TYPE_PING 6u
#define LORA_FRAME_TYPE_PONG 7u

typedef struct {
    uint8_t type;
    uint8_t seq;
    uint16_t source;
    uint16_t destination;
    const uint8_t *payload;
    uint8_t length;
} lora_frame_t;

size_t lora_frame_build(uint8_t *buffer, size_t capacity, uint8_t type, uint8_t seq,
                        uint16_t source, uint16_t destination,
                        const uint8_t *payload, uint8_t length,
                        const uint8_t *key, size_t key_length);
int lora_frame_parse(const uint8_t *buffer, uint8_t length, lora_frame_t *frame,
                     const uint8_t *key, size_t key_length);

#endif
