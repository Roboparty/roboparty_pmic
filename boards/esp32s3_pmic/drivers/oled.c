#include "oled.h"

#include <string.h>

#include "board_esp32s3.h"
#include "oled_font.h"

#define OLED_I2C_ADDR 0x3Cu
#define OLED_CMD 0x00u
#define OLED_DATA 0x40u

static uint8_t s_oled_ok;

static int oled_write(uint8_t control, const uint8_t *data, size_t length)
{
    if (!s_oled_ok) {
        return -1;
    }

    while (length > 0u) {
        size_t chunk = length > 16u ? 16u : length;
        if (board_i2c_write(OLED_I2C_ADDR, control, data, chunk) != 0) {
            s_oled_ok = 0u;
            return -1;
        }
        data += chunk;
        length -= chunk;
    }

    return 0;
}

static int oled_write_cmd(uint8_t command)
{
    return oled_write(OLED_CMD, &command, 1u);
}

static int oled_set_pos(uint8_t x, uint8_t page)
{
    if (oled_write_cmd((uint8_t)(0xB0u + (page & 0x07u))) != 0 ||
        oled_write_cmd((uint8_t)(x & 0x0Fu)) != 0 ||
        oled_write_cmd((uint8_t)(0x10u | ((x >> 4) & 0x0Fu))) != 0) {
        return -1;
    }
    return 0;
}

int oled_init(void)
{
    static const uint8_t init_cmds[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0x8D, 0x14, 0x20, 0x02, 0xA1, 0xC8, 0xDA, 0x12,
        0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6,
        0xAF,
    };

    s_oled_ok = 1u;
    for (size_t i = 0; i < sizeof(init_cmds); i++) {
        if (oled_write_cmd(init_cmds[i]) != 0) {
            s_oled_ok = 0u;
            return -1;
        }
    }

    oled_clear();
    return s_oled_ok ? 0 : -1;
}

void oled_clear(void)
{
    static const uint8_t zeros[16] = {0};

    for (uint8_t page = 0; page < 8u; page++) {
        if (oled_set_pos(0u, page) != 0) {
            return;
        }
        for (uint8_t x = 0; x < 128u; x = (uint8_t)(x + 16u)) {
            (void)oled_write(OLED_DATA, zeros, sizeof(zeros));
        }
    }
}

void oled_show_string(uint8_t x, uint8_t page, const char *text)
{
    if (!s_oled_ok || text == NULL || page > 7u) {
        return;
    }

    if (oled_set_pos(x, page) != 0) {
        return;
    }

    while (*text != '\0' && x <= 121u) {
        uint8_t chr = (uint8_t)*text++;
        uint8_t index;
        uint8_t glyph[6];

        if (chr < 0x20u || chr > 0x7Eu) {
            chr = 0x20u;
        }
        index = (uint8_t)(chr - 0x20u);
        for (uint8_t i = 0; i < 6u; i++) {
            glyph[i] = F6x8[index][i];
        }
        (void)oled_write(OLED_DATA, glyph, sizeof(glyph));
        x = (uint8_t)(x + 6u);
    }
}
