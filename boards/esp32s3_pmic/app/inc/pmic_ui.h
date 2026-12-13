#ifndef PMIC_UI_H
#define PMIC_UI_H

#include <stdint.h>

#define PMIC_UI_PAGES 2u

#define PMIC_UI_BTN1_SHORT (1u << 0)
#define PMIC_UI_BTN2_SHORT (1u << 1)
#define PMIC_UI_BTN1_LONG (1u << 2)
#define PMIC_UI_BTN2_LONG (1u << 3)

#define PMIC_UI_RGB_AUTO 0u
#define PMIC_UI_RGB_RED 1u
#define PMIC_UI_RGB_GREEN 2u
#define PMIC_UI_RGB_BLUE 3u
#define PMIC_UI_RGB_OFF 4u
#define PMIC_UI_RGB_CUSTOM 5u

typedef struct {
    float v48;
    float v5;
    float temperature;
    uint32_t faults;
    uint32_t bms_age_ms;
    uint16_t pack_mv;
    int32_t current_ma;
    uint16_t cell_min_mv;
    uint16_t cell_max_mv;
    uint8_t output_on;
    uint8_t bms_online;
    uint8_t soc;
    uint8_t lora_ready;
    uint8_t estop;
    uint32_t lora_rx;
    uint32_t lora_tx;
} pmic_ui_status_t;

void pmic_ui_init(void);
void pmic_ui_render(const pmic_ui_status_t *status);
uint8_t pmic_ui_poll_buttons(void);
void pmic_ui_next_page(void);
void pmic_ui_set_page(uint8_t page);
uint8_t pmic_ui_page(void);
void pmic_ui_set_rgb(uint8_t red, uint8_t green, uint8_t blue);
void pmic_ui_set_rgb_mode(uint8_t mode);
uint8_t pmic_ui_rgb_mode(void);
void pmic_ui_set_ws2812_count(uint8_t count);
uint8_t pmic_ui_ws2812_count(void);

#endif
