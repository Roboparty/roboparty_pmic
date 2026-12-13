#include "lora_frame.h"

#include <string.h>

typedef struct {
    uint32_t state[8];
    uint64_t bits;
    uint8_t buffer[64];
    size_t used;
} sha256_context_t;

static const uint32_t sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static uint32_t rotr32(uint32_t value, uint32_t count)
{
    return (value >> count) | (value << (32u - count));
}

static void sha256_transform(sha256_context_t *context, const uint8_t *block)
{
    uint32_t w[64];
    uint32_t a, b, c, d, e, f, g, h;

    for (uint8_t i = 0; i < 16u; i++) {
        w[i] = ((uint32_t)block[i * 4u] << 24) |
               ((uint32_t)block[i * 4u + 1u] << 16) |
               ((uint32_t)block[i * 4u + 2u] << 8) |
               (uint32_t)block[i * 4u + 3u];
    }
    for (uint8_t i = 16u; i < 64u; i++) {
        uint32_t s0 = rotr32(w[i - 15u], 7u) ^ rotr32(w[i - 15u], 18u) ^ (w[i - 15u] >> 3);
        uint32_t s1 = rotr32(w[i - 2u], 17u) ^ rotr32(w[i - 2u], 19u) ^ (w[i - 2u] >> 10);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }

    a = context->state[0];
    b = context->state[1];
    c = context->state[2];
    d = context->state[3];
    e = context->state[4];
    f = context->state[5];
    g = context->state[6];
    h = context->state[7];

    for (uint8_t i = 0; i < 64u; i++) {
        uint32_t s1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + s1 + ch + sha256_k[i] + w[i];
        uint32_t s0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = s0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    context->state[0] += a;
    context->state[1] += b;
    context->state[2] += c;
    context->state[3] += d;
    context->state[4] += e;
    context->state[5] += f;
    context->state[6] += g;
    context->state[7] += h;
}

static void sha256_init(sha256_context_t *context)
{
    context->state[0] = 0x6a09e667u;
    context->state[1] = 0xbb67ae85u;
    context->state[2] = 0x3c6ef372u;
    context->state[3] = 0xa54ff53au;
    context->state[4] = 0x510e527fu;
    context->state[5] = 0x9b05688cu;
    context->state[6] = 0x1f83d9abu;
    context->state[7] = 0x5be0cd19u;
    context->bits = 0u;
    context->used = 0u;
}

static void sha256_update(sha256_context_t *context, const uint8_t *data, size_t length)
{
    context->bits += (uint64_t)length * 8u;
    while (length > 0u) {
        context->buffer[context->used++] = *data++;
        length--;
        if (context->used == 64u) {
            sha256_transform(context, context->buffer);
            context->used = 0u;
        }
    }
}

static void sha256_final(sha256_context_t *context, uint8_t digest[32])
{
    uint64_t bits = context->bits;

    context->buffer[context->used++] = 0x80u;
    if (context->used > 56u) {
        while (context->used < 64u) {
            context->buffer[context->used++] = 0u;
        }
        sha256_transform(context, context->buffer);
        context->used = 0u;
    }
    while (context->used < 56u) {
        context->buffer[context->used++] = 0u;
    }
    for (uint8_t i = 0; i < 8u; i++) {
        context->buffer[56u + i] = (uint8_t)(bits >> (56u - i * 8u));
    }
    sha256_transform(context, context->buffer);

    for (uint8_t i = 0; i < 8u; i++) {
        digest[i * 4u] = (uint8_t)(context->state[i] >> 24);
        digest[i * 4u + 1u] = (uint8_t)(context->state[i] >> 16);
        digest[i * 4u + 2u] = (uint8_t)(context->state[i] >> 8);
        digest[i * 4u + 3u] = (uint8_t)context->state[i];
    }
}

static void hmac_sha256(const uint8_t *key, size_t key_length,
                        const uint8_t *data, size_t data_length, uint8_t digest[32])
{
    uint8_t normalized[64] = {0};
    uint8_t inner[32];
    uint8_t ipad[64];
    uint8_t opad[64];
    sha256_context_t context;

    if (key_length > sizeof(normalized)) {
        sha256_init(&context);
        sha256_update(&context, key, key_length);
        sha256_final(&context, normalized);
    } else {
        memcpy(normalized, key, key_length);
    }

    for (uint8_t i = 0; i < 64u; i++) {
        ipad[i] = normalized[i] ^ 0x36u;
        opad[i] = normalized[i] ^ 0x5Cu;
    }

    sha256_init(&context);
    sha256_update(&context, ipad, sizeof(ipad));
    sha256_update(&context, data, data_length);
    sha256_final(&context, inner);

    sha256_init(&context);
    sha256_update(&context, opad, sizeof(opad));
    sha256_update(&context, inner, sizeof(inner));
    sha256_final(&context, digest);
}

static int lora_mic(const uint8_t *data, size_t length, const uint8_t *key,
                    size_t key_length, uint8_t *mic)
{
    uint8_t digest[32];

    if (key == NULL || key_length == 0u) {
        return -1;
    }

    hmac_sha256(key, key_length, data, length, digest);
    memcpy(mic, digest, LORA_FRAME_MIC_LEN);
    return 0;
}

static int lora_mic_equal(const uint8_t *a, const uint8_t *b, size_t length)
{
    uint8_t diff = 0u;

    for (size_t i = 0; i < length; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0u ? 0 : -1;
}

size_t lora_frame_build(uint8_t *buffer, size_t capacity, uint8_t type, uint8_t seq,
                        uint16_t source, uint16_t destination,
                        const uint8_t *payload, uint8_t length,
                        const uint8_t *key, size_t key_length)
{
    size_t offset = 0u;
    uint8_t mic[LORA_FRAME_MIC_LEN];

    if (buffer == NULL ||
        capacity < LORA_FRAME_HEADER_LEN + LORA_FRAME_MIC_LEN) {
        return 0u;
    }
    if (length > LORA_FRAME_MAX_PAYLOAD) {
        length = LORA_FRAME_MAX_PAYLOAD;
    }
    if (LORA_FRAME_HEADER_LEN + length + LORA_FRAME_MIC_LEN > capacity) {
        return 0u;
    }

    memset(buffer, 0, capacity);
    buffer[offset++] = LORA_FRAME_MAGIC0;
    buffer[offset++] = LORA_FRAME_MAGIC1;
    buffer[offset++] = LORA_FRAME_VERSION;
    buffer[offset++] = type;
    buffer[offset++] = seq;
    buffer[offset++] = (uint8_t)(source >> 8);
    buffer[offset++] = (uint8_t)source;
    buffer[offset++] = (uint8_t)(destination >> 8);
    buffer[offset++] = (uint8_t)destination;
    buffer[offset++] = length;
    if (length > 0u && payload != NULL) {
        memcpy(&buffer[offset], payload, length);
        offset += length;
    }

    if (lora_mic(buffer, offset, key, key_length, mic) != 0) {
        return 0u;
    }
    memcpy(&buffer[offset], mic, LORA_FRAME_MIC_LEN);
    offset += LORA_FRAME_MIC_LEN;
    return offset;
}

int lora_frame_parse(const uint8_t *buffer, uint8_t length, lora_frame_t *frame,
                     const uint8_t *key, size_t key_length)
{
    uint8_t mic[LORA_FRAME_MIC_LEN];

    if (buffer == NULL || frame == NULL ||
        length < LORA_FRAME_HEADER_LEN + LORA_FRAME_MIC_LEN) {
        return -1;
    }
    if (buffer[0] != LORA_FRAME_MAGIC0 || buffer[1] != LORA_FRAME_MAGIC1 ||
        buffer[2] != LORA_FRAME_VERSION) {
        return -1;
    }

    frame->type = buffer[3];
    frame->seq = buffer[4];
    frame->source = (uint16_t)(((uint16_t)buffer[5] << 8) | buffer[6]);
    frame->destination = (uint16_t)(((uint16_t)buffer[7] << 8) | buffer[8]);
    frame->length = buffer[9];
    if (frame->length > LORA_FRAME_MAX_PAYLOAD ||
        (size_t)frame->length + LORA_FRAME_HEADER_LEN + LORA_FRAME_MIC_LEN > length) {
        return -1;
    }

    if (lora_mic(buffer, LORA_FRAME_HEADER_LEN + frame->length, key, key_length, mic) != 0 ||
        lora_mic_equal(mic, &buffer[LORA_FRAME_HEADER_LEN + frame->length],
                       LORA_FRAME_MIC_LEN) != 0) {
        return -1;
    }

    frame->payload = &buffer[LORA_FRAME_HEADER_LEN];
    return 0;
}
