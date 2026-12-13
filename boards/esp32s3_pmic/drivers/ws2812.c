#include "ws2812.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdlib.h>
#include <string.h>

#include <driver/rmt_encoder.h>
#include <driver/rmt_tx.h>
#include <esp_check.h>
#include <esp_log.h>

#define WS2812_GPIO 18
#define WS2812_RESOLUTION_HZ 10000000
#define WS2812_TAG "ws2812"

typedef struct {
    rmt_encoder_t base;
    rmt_encoder_t *bytes_encoder;
    rmt_encoder_t *copy_encoder;
    int state;
    rmt_symbol_word_t reset_code;
} ws2812_encoder_t;

static rmt_channel_handle_t s_channel;
static rmt_encoder_handle_t s_encoder;
static uint8_t s_pixels[WS2812_LED_COUNT * 3u];
static uint8_t s_count = WS2812_LED_DEFAULT;
static uint8_t s_ready;

static size_t ws2812_encode(rmt_encoder_t *encoder, rmt_channel_handle_t channel,
                            const void *primary_data, size_t data_size,
                            rmt_encode_state_t *ret_state)
{
    ws2812_encoder_t *led = __containerof(encoder, ws2812_encoder_t, base);
    rmt_encode_state_t session_state = RMT_ENCODING_RESET;
    rmt_encode_state_t state = RMT_ENCODING_RESET;
    size_t encoded = 0;

    if (led->state == 0) {
        encoded += led->bytes_encoder->encode(led->bytes_encoder, channel, primary_data,
                                              data_size, &session_state);
        if (session_state & RMT_ENCODING_COMPLETE) {
            led->state = 1;
            state |= RMT_ENCODING_COMPLETE;
        }
        if (session_state & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
            goto out;
        }
    }

    if (led->state == 1) {
        encoded += led->copy_encoder->encode(led->copy_encoder, channel, &led->reset_code,
                                             sizeof(led->reset_code), &session_state);
        if (session_state & RMT_ENCODING_COMPLETE) {
            led->state = 0;
            state |= RMT_ENCODING_COMPLETE;
        }
        if (session_state & RMT_ENCODING_MEM_FULL) {
            state |= RMT_ENCODING_MEM_FULL;
            goto out;
        }
    }

out:
    *ret_state = state;
    return encoded;
}

static esp_err_t ws2812_encoder_reset(rmt_encoder_t *encoder)
{
    ws2812_encoder_t *led = __containerof(encoder, ws2812_encoder_t, base);
    rmt_encoder_reset(led->bytes_encoder);
    rmt_encoder_reset(led->copy_encoder);
    led->state = 0;
    return ESP_OK;
}

static esp_err_t ws2812_encoder_del(rmt_encoder_t *encoder)
{
    ws2812_encoder_t *led = __containerof(encoder, ws2812_encoder_t, base);
    if (led->bytes_encoder != NULL) {
        rmt_del_encoder(led->bytes_encoder);
    }
    if (led->copy_encoder != NULL) {
        rmt_del_encoder(led->copy_encoder);
    }
    free(led);
    return ESP_OK;
}

static esp_err_t ws2812_encoder_new(rmt_encoder_handle_t *ret_encoder)
{
    esp_err_t ret = ESP_OK;
    ws2812_encoder_t *led = calloc(1, sizeof(ws2812_encoder_t));
    ESP_RETURN_ON_FALSE(led != NULL, ESP_ERR_NO_MEM, WS2812_TAG, "no memory");

    led->base.encode = ws2812_encode;
    led->base.reset = ws2812_encoder_reset;
    led->base.del = ws2812_encoder_del;

    rmt_bytes_encoder_config_t bytes_config = {
        .bit0 = {
            .level0 = 1,
            .duration0 = 3,
            .level1 = 0,
            .duration1 = 9,
        },
        .bit1 = {
            .level0 = 1,
            .duration0 = 9,
            .level1 = 0,
            .duration1 = 3,
        },
        .flags.msb_first = 1,
    };
    ESP_GOTO_ON_ERROR(rmt_new_bytes_encoder(&bytes_config, &led->bytes_encoder),
                      err, WS2812_TAG, "bytes encoder failed");

    rmt_copy_encoder_config_t copy_config = {};
    ESP_GOTO_ON_ERROR(rmt_new_copy_encoder(&copy_config, &led->copy_encoder),
                      err, WS2812_TAG, "copy encoder failed");

    uint32_t reset_ticks = WS2812_RESOLUTION_HZ / 1000000u * 50u / 2u;
    led->reset_code = (rmt_symbol_word_t){
        .level0 = 0,
        .duration0 = reset_ticks,
        .level1 = 0,
        .duration1 = reset_ticks,
    };

    *ret_encoder = &led->base;
    return ESP_OK;

err:
    if (led->bytes_encoder != NULL) {
        rmt_del_encoder(led->bytes_encoder);
    }
    if (led->copy_encoder != NULL) {
        rmt_del_encoder(led->copy_encoder);
    }
    free(led);
    return ret;
}

int ws2812_init(void)
{
    rmt_tx_channel_config_t channel_config = {
        .gpio_num = WS2812_GPIO,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = WS2812_RESOLUTION_HZ,
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
    };

    if (rmt_new_tx_channel(&channel_config, &s_channel) != ESP_OK) {
        ESP_LOGW(WS2812_TAG, "channel create failed");
        return -1;
    }
    if (ws2812_encoder_new(&s_encoder) != ESP_OK) {
        ESP_LOGW(WS2812_TAG, "encoder create failed");
        return -1;
    }
    if (rmt_enable(s_channel) != ESP_OK) {
        ESP_LOGW(WS2812_TAG, "channel enable failed");
        return -1;
    }

    s_ready = 1u;
    ws2812_set(0u, 0u, 0u);
    return 0;
}

void ws2812_set_count(uint8_t count)
{
    if (count == 0u) {
        count = 1u;
    }
    if (count > WS2812_LED_COUNT) {
        count = WS2812_LED_COUNT;
    }
    s_count = count;
}

uint8_t ws2812_count(void)
{
    return s_count;
}

void ws2812_set(uint8_t red, uint8_t green, uint8_t blue)
{
    rmt_transmit_config_t tx_config = {
        .loop_count = 0,
    };

    if (!s_ready) {
        return;
    }

    for (uint8_t i = 0; i < s_count; i++) {
        s_pixels[i * 3u + 0u] = green;
        s_pixels[i * 3u + 1u] = red;
        s_pixels[i * 3u + 2u] = blue;
    }

    if (rmt_transmit(s_channel, s_encoder, s_pixels, (size_t)s_count * 3u, &tx_config) == ESP_OK) {
        (void)rmt_tx_wait_all_done(s_channel, portMAX_DELAY);
    }
}
