#ifndef RPO_TMP112_DECODE_H
#define RPO_TMP112_DECODE_H

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

static inline int tmp112_decode(uint16_t raw, bool extended, int32_t *microdegrees)
{
    const unsigned bits = extended ? 13U : 12U;
    int32_t code = raw >> (extended ? 3U : 4U);

    if ((code & (1U << (bits - 1U))) != 0) {
        code -= (int32_t)(1U << bits);
    }
    const int32_t result = code * 62500;
    if (result < -55000000 || result > 150000000) {
        return -ERANGE;
    }
    *microdegrees = result;
    return 0;
}

#endif
