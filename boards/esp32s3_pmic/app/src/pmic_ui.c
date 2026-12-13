#include "pmic_ui.h"

#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_timer.h>

#include "board_esp32s3.h"
#include "eeprom.h"
#include "oled.h"
#include "ws2812.h"

#define PMIC_UI_TAG "ui"
#define PMIC_UI_DEBOUNCE_MS 20u
#define PMIC_UI_LONG_MS 1000u

#define PMIC_UI_CFG_ADDR 0x00u
#define PMIC_UI_CFG_MAGIC 0xA5u
#define PMIC_UI_CFG_VERSION 1u

typedef struct {
    uint8_t raw;
    uint8_t stable;
    uint8_t long_sent;
    uint32_t raw_ms;
    uint32_t press_ms;
} pmic_button_t;

typedef struct {
    uint8_t magic;
    uint8_t version;
    uint8_t page;
    uint8_t rgb_mode;
    uint8_t ws2812_count;
    uint8_t reserved;
    uint16_t crc;
} pmic_ui_cfg_t;

static pmic_button_t s_buttons[2];
static uint8_t s_page;
static uint8_t s_rgb_mode;

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void ui_line(uint8_t page, const char *format, ...)
{
    char text[64];
    char line[22];
    va_list args;
    size_t length;

    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);

    memset(line, ' ', sizeof(line) - 1u);
    line[sizeof(line) - 1u] = '\0';
    length = strlen(text);
    if (length > sizeof(line) - 1u) {
        length = sizeof(line) - 1u;
    }
    memcpy(line, text, length);
    oled_show_string(0u, page, line);
}

static uint16_t ui_crc16(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xFFFFu;

    for (size_t i = 0; i < length; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t bit = 0; bit < 8u; bit++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }

    return crc;
}

static uint16_t ui_config_crc(const pmic_ui_cfg_t *cfg)
{
    return ui_crc16((const uint8_t *)cfg, 6u);
}

static void ui_save_config(void)
{
    pmic_ui_cfg_t cfg = {
        .magic = PMIC_UI_CFG_MAGIC,
        .version = PMIC_UI_CFG_VERSION,
        .page = s_page,
        .rgb_mode = s_rgb_mode,
        .ws2812_count = ws2812_count(),
        .reserved = 0u,
        .crc = 0u,
    };

    cfg.crc = ui_config_crc(&cfg);
    (void)eeprom_write(PMIC_UI_CFG_ADDR, (const uint8_t *)&cfg, sizeof(cfg));
}

static void ui_apply_rgb(uint8_t red, uint8_t green, uint8_t blue)
{
    board_rgb_set(red, green, blue);
    ws2812_set(red, green, blue);
}

static void ui_apply_fixed_rgb(void)
{
    switch (s_rgb_mode) {
    case PMIC_UI_RGB_RED:
        ui_apply_rgb(64u, 0u, 0u);
        break;
    case PMIC_UI_RGB_GREEN:
        ui_apply_rgb(0u, 64u, 0u);
        break;
    case PMIC_UI_RGB_BLUE:
        ui_apply_rgb(0u, 0u, 64u);
        break;
    case PMIC_UI_RGB_OFF:
        ui_apply_rgb(0u, 0u, 0u);
        break;
    default:
        break;
    }
}

void pmic_ui_init(void)
{
    pmic_ui_cfg_t cfg;

    s_page = 0u;
    s_rgb_mode = PMIC_UI_RGB_AUTO;

    if (eeprom_read(PMIC_UI_CFG_ADDR, (uint8_t *)&cfg, sizeof(cfg)) == 0 &&
        cfg.magic == PMIC_UI_CFG_MAGIC &&
        cfg.version == PMIC_UI_CFG_VERSION &&
        cfg.crc == ui_config_crc(&cfg)) {
        s_page = cfg.page;
        s_rgb_mode = cfg.rgb_mode;
        ws2812_set_count(cfg.ws2812_count);
    } else {
        ui_save_config();
    }

    if (s_page >= PMIC_UI_PAGES) {
        s_page = 0u;
    }
    if (s_rgb_mode > PMIC_UI_RGB_OFF) {
        s_rgb_mode = PMIC_UI_RGB_AUTO;
    }

    s_buttons[0].stable = board_gpio_read(BOARD_PIN_BUTTON_1) == 0;
    s_buttons[1].stable = board_gpio_read(BOARD_PIN_BUTTON_2) == 0;
    s_buttons[0].raw = s_buttons[0].stable;
    s_buttons[1].raw = s_buttons[1].stable;

    if (oled_init() != 0) {
        ESP_LOGW(PMIC_UI_TAG, "oled init failed");
    }
    if (ws2812_init() != 0) {
        ESP_LOGW(PMIC_UI_TAG, "ws2812 init failed");
    }

    ui_apply_fixed_rgb();
}

uint8_t pmic_ui_poll_buttons(void)
{
    uint32_t now = now_ms();
    uint8_t events = 0u;
    const int pins[2] = {BOARD_PIN_BUTTON_1, BOARD_PIN_BUTTON_2};

    for (uint8_t i = 0; i < 2u; i++) {
        pmic_button_t *button = &s_buttons[i];
        uint8_t raw = board_gpio_read(pins[i]) == 0 ? 1u : 0u;

        if (raw != button->raw) {
            button->raw = raw;
            button->raw_ms = now;
        }

        if ((now - button->raw_ms) >= PMIC_UI_DEBOUNCE_MS &&
            button->stable != button->raw) {
            button->stable = button->raw;
            if (button->stable) {
                button->press_ms = now;
                button->long_sent = 0u;
            } else if (!button->long_sent) {
                events |= (uint8_t)(i == 0u ? PMIC_UI_BTN1_SHORT : PMIC_UI_BTN2_SHORT);
            }
        }

        if (button->stable && !button->long_sent &&
            (now - button->press_ms) >= PMIC_UI_LONG_MS) {
            button->long_sent = 1u;
            events |= (uint8_t)(i == 0u ? PMIC_UI_BTN1_LONG : PMIC_UI_BTN2_LONG);
        }
    }

    return events;
}

void pmic_ui_next_page(void)
{
    s_page = (uint8_t)((s_page + 1u) % PMIC_UI_PAGES);
    ui_save_config();
}

void pmic_ui_set_page(uint8_t page)
{
    if (page < PMIC_UI_PAGES) {
        s_page = page;
        ui_save_config();
    }
}

uint8_t pmic_ui_page(void)
{
    return s_page;
}

void pmic_ui_set_rgb(uint8_t red, uint8_t green, uint8_t blue)
{
    s_rgb_mode = PMIC_UI_RGB_CUSTOM;
    ui_apply_rgb(red, green, blue);
}

void pmic_ui_set_rgb_mode(uint8_t mode)
{
    if (mode > PMIC_UI_RGB_OFF) {
        return;
    }
    s_rgb_mode = mode;
    ui_apply_fixed_rgb();
    ui_save_config();
}

uint8_t pmic_ui_rgb_mode(void)
{
    return s_rgb_mode;
}

void pmic_ui_set_ws2812_count(uint8_t count)
{
    ws2812_set_count(count);
    ui_save_config();
    ui_apply_fixed_rgb();
}

uint8_t pmic_ui_ws2812_count(void)
{
    return ws2812_count();
}

static void ui_auto_rgb(const pmic_ui_status_t *status)
{
    if (status->estop || status->faults != 0u) {
        ui_apply_rgb(64u, 0u, 0u);
    } else if (status->output_on) {
        ui_apply_rgb(0u, 64u, 0u);
    } else {
        ui_apply_rgb(0u, 0u, 24u);
    }
}

void pmic_ui_render(const pmic_ui_status_t *status)
{
    if (status == NULL) {
        return;
    }

    if (s_rgb_mode == PMIC_UI_RGB_AUTO) {
        ui_auto_rgb(status);
    }

    if (s_page == 0u) {
        ui_line(0u, "RPO PMIC");
        ui_line(1u, "48V:%5.1fV 5V:%4.2fV", status->v48, status->v5);
        ui_line(2u, "T:%5.1fC OUT:%s", status->temperature,
                status->output_on ? "ON" : "OFF");
        ui_line(3u, "BMS:%s SOC:%3u%%", status->bms_online ? "ON" : "OFF",
                (unsigned)status->soc);
        ui_line(4u, "FLT:%08lX", (unsigned long)status->faults);
        ui_line(5u, "LORA:%s ESTP:%s", status->lora_ready ? "ON" : "OFF",
                status->estop ? "YES" : "NO");
        ui_line(6u, "PAGE:0 BTN1=NEXT");
        ui_line(7u, "");
    } else {
        ui_line(0u, "PACK:%5umV", (unsigned)status->pack_mv);
        ui_line(1u, "I:%ldmA SOC:%u%%", (long)status->current_ma,
                (unsigned)status->soc);
        ui_line(2u, "CELL:%u/%umV", (unsigned)status->cell_min_mv,
                (unsigned)status->cell_max_mv);
        if (status->bms_online) {
            ui_line(3u, "BMSAGE:%lums", (unsigned long)status->bms_age_ms);
        } else {
            ui_line(3u, "BMSAGE:--");
        }
        ui_line(4u, "LORA RX:%lu", (unsigned long)status->lora_rx);
        ui_line(5u, "LORA TX:%lu", (unsigned long)status->lora_tx);
        ui_line(6u, "PAGE:1 BTN1=NEXT");
        ui_line(7u, "");
    }
}
