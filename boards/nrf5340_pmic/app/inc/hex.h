#ifndef RPO_HEX_H
#define RPO_HEX_H

#include <stddef.h>
#include <stdint.h>

/* Encode src as lowercase hex. Always NUL-terminates when dst_size > 0 and
 * returns the number of source bytes encoded (truncated to fit).
 */
static inline size_t hex_encode(const uint8_t *src, size_t len, char *dst,
                                size_t dst_size)
{
    static const char digits[] = "0123456789abcdef";
    size_t i;

    if (dst_size == 0U) {
        return 0U;
    }
    for (i = 0U; i < len; ++i) {
        if ((2U * i) + 3U > dst_size) {
            break;
        }
        dst[2U * i] = digits[src[i] >> 4];
        dst[(2U * i) + 1U] = digits[src[i] & 0x0FU];
    }
    dst[2U * i] = '\0';
    return i;
}

#endif
