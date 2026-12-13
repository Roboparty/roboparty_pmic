#ifndef RPO_CLI_H
#define RPO_CLI_H

#include <stddef.h>
#include <stdint.h>

#define PMIC_EEPROM_MAX_OFFSET 2047U
#define PMIC_EEPROM_MAX_READ 128U

enum pmic_command {
    PMIC_CMD_INVALID = -1,
    PMIC_CMD_NONE = 0,
    PMIC_CMD_HELP,
    PMIC_CMD_VERSION,
    PMIC_CMD_STATUS,
    PMIC_CMD_TEMP,
    PMIC_CMD_BUTTON,
    PMIC_CMD_RECOVER,
    PMIC_CMD_EEPROM,
};

struct pmic_request {
    enum pmic_command command;
    uint16_t offset;
    uint16_t length;
};

static inline char pmic_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static inline const char *pmic_skip_space(const char *p)
{
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    return p;
}

static inline int pmic_match_word(const char **cursor, const char *word)
{
    const char *p = *cursor;

    while (*word != '\0') {
        if (pmic_lower(*p) != *word) {
            return 0;
        }
        ++p;
        ++word;
    }
    if ((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_') {
        return 0;
    }
    *cursor = p;
    return 1;
}

static inline int pmic_parse_uint(const char **cursor, unsigned max, unsigned *out)
{
    const char *p = *cursor;
    unsigned value = 0U;
    int digits = 0;

    while (*p >= '0' && *p <= '9') {
        const unsigned digit = (unsigned)(*p - '0');

        if ((value > max / 10U) ||
            (value == max / 10U && digit > max % 10U)) {
            return -1;
        }
        value = (value * 10U) + digit;
        digits = 1;
        ++p;
    }
    if (digits == 0) {
        return -1;
    }
    *out = value;
    *cursor = p;
    return 0;
}

/* Parse one read-only command line. Returns 0 on success (including empty
 * input), or -1 for unknown commands and malformed arguments.
 */
static inline int pmic_parse_command(const char *line, struct pmic_request *out)
{
    const char *p = pmic_skip_space(line);

    out->command = PMIC_CMD_NONE;
    out->offset = 0U;
    out->length = 0U;

    if (*p == '\0') {
        return 0;
    }
    if (pmic_match_word(&p, "help")) {
        out->command = PMIC_CMD_HELP;
    } else if (pmic_match_word(&p, "version")) {
        out->command = PMIC_CMD_VERSION;
    } else if (pmic_match_word(&p, "status")) {
        out->command = PMIC_CMD_STATUS;
    } else if (pmic_match_word(&p, "temp")) {
        out->command = PMIC_CMD_TEMP;
    } else if (pmic_match_word(&p, "button")) {
        out->command = PMIC_CMD_BUTTON;
    } else if (pmic_match_word(&p, "recover")) {
        out->command = PMIC_CMD_RECOVER;
    } else if (pmic_match_word(&p, "eeprom")) {
        unsigned offset;
        unsigned length;

        p = pmic_skip_space(p);
        if (pmic_parse_uint(&p, PMIC_EEPROM_MAX_OFFSET, &offset) != 0) {
            out->command = PMIC_CMD_INVALID;
            return -1;
        }
        p = pmic_skip_space(p);
        if (pmic_parse_uint(&p, PMIC_EEPROM_MAX_READ, &length) != 0 ||
            length == 0U) {
            out->command = PMIC_CMD_INVALID;
            return -1;
        }
        out->command = PMIC_CMD_EEPROM;
        out->offset = (uint16_t)offset;
        out->length = (uint16_t)length;
    } else {
        out->command = PMIC_CMD_INVALID;
        return -1;
    }

    p = pmic_skip_space(p);
    if (*p != '\0') {
        out->command = PMIC_CMD_INVALID;
        return -1;
    }
    return 0;
}

#endif
