#include "lora_app.h"

#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_attr.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <nvs.h>

#include "board_esp32s3.h"
#include "lora_frame.h"
#include "lr1121_config.h"
#include "lr11xx_radio.h"
#include "lr11xx_regmem.h"
#include "lr11xx_system.h"

#define LORA_APP_TAG "lora"
#define LORA_IRQ_MASK (LR11XX_SYSTEM_IRQ_TX_DONE | LR11XX_SYSTEM_IRQ_RX_DONE | \
                       LR11XX_SYSTEM_IRQ_TIMEOUT | LR11XX_SYSTEM_IRQ_CRC_ERROR | \
                       LR11XX_SYSTEM_IRQ_HEADER_ERROR)
#define LORA_RX_TIMEOUT_MS 60000u

#define LORA_BROADCAST 0xFFFFu
#define LORA_ESTOP_DEDUP_MS 5000u
#define LORA_ACK_TIMEOUT_MS 500u
#define LORA_FRAG_DATA_MAX (LORA_FRAME_MAX_PAYLOAD - 3u)
#define LORA_FRAG_MAX ((LORA_TEXT_MAX + LORA_FRAG_DATA_MAX - 1u) / LORA_FRAG_DATA_MAX)
#define LORA_RX_TEXT_TIMEOUT_MS 10000u

extern lr1121_t lr1121;

static SemaphoreHandle_t s_lock;
static SemaphoreHandle_t s_irq_sem;
static lora_status_t s_status;
static lora_estop_cb_t s_estop_callback;
static uint8_t s_tx_pending;
static uint8_t s_tx_seq;
static uint16_t s_device_id;
static uint16_t s_last_estop_source;
static uint8_t s_last_estop_seq;
static uint32_t s_last_estop_ms;
static uint8_t s_last_estop_valid;
static uint8_t s_ack_seq;
static uint32_t s_ack_ms;
static uint8_t s_pong_seq;
static uint32_t s_pong_ms;

typedef struct {
    uint8_t active;
    uint16_t source;
    uint8_t msg_id;
    uint8_t count;
    uint8_t mask;
    uint8_t lengths[LORA_FRAG_MAX];
    char text[LORA_TEXT_MAX];
    uint32_t last_ms;
} lora_rx_text_t;

static lora_rx_text_t s_rx_text;
static uint8_t s_key[32] = {
    0x52, 0x50, 0x4F, 0x2D, 0x50, 0x4D, 0x49, 0x43,
    0x2D, 0x4C, 0x4F, 0x52, 0x41, 0x2D, 0x4B, 0x45,
    0x59, 0x2D, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
    0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x31,
};
static size_t s_key_length = sizeof(s_key);
static uint8_t s_key_provisioned;

static uint32_t lora_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void IRAM_ATTR lora_isr(void *argument)
{
    BaseType_t higher_priority = pdFALSE;

    (void)argument;
    if (s_irq_sem != NULL) {
        (void)xSemaphoreGiveFromISR(s_irq_sem, &higher_priority);
    }
    portYIELD_FROM_ISR(higher_priority);
}

static int lora_wait_ready(void)
{
    for (uint8_t i = 0; i < 20u; i++) {
        if (board_gpio_read(RADIO_BUSY) == 0) {
            return 0;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return -1;
}

static int lora_startup(void)
{
    lora_init_io_context(&lr1121);
    lora_init_io(&lr1121);
    lora_init_irq(&lr1121, lora_isr);

    board_gpio_write(RADIO_RESET, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    board_gpio_write(RADIO_RESET, 1);
    vTaskDelay(pdMS_TO_TICKS(10));

    if (lora_wait_ready() != 0) {
        ESP_LOGE(LORA_APP_TAG, "radio not responding");
        return -1;
    }

    lora_spi_init(&lr1121);
    lora_system_init(&lr1121);
    lora_radio_init(&lr1121);

    lr11xx_system_version_t version;
    if (lr11xx_system_get_version(&lr1121, &version) != 0) {
        ESP_LOGE(LORA_APP_TAG, "version read failed");
        return -1;
    }

    if (lr11xx_system_set_dio_irq_params(&lr1121, LORA_IRQ_MASK, 0) != 0 ||
        lr11xx_system_clear_irq_status(&lr1121, LR11XX_SYSTEM_IRQ_ALL_MASK) != 0) {
        ESP_LOGE(LORA_APP_TAG, "irq setup failed");
        return -1;
    }

    if (lr11xx_radio_set_rx(&lr1121, LORA_RX_TIMEOUT_MS) != 0) {
        ESP_LOGE(LORA_APP_TAG, "rx start failed");
        return -1;
    }

    ESP_LOGI(LORA_APP_TAG, "ready fw=%04x type=%u id=%04x", (unsigned)version.fw,
             (unsigned)version.type, (unsigned)s_device_id);
    return 0;
}

static int lora_send_frame_locked(uint8_t type, uint8_t seq, uint16_t destination,
                                  const uint8_t *payload, uint8_t length)
{
    uint8_t buffer[LORA_FRAME_MAX];
    size_t frame_length;

    if (!s_status.ready || s_tx_pending) {
        return -1;
    }

    frame_length = lora_frame_build(buffer, sizeof(buffer), type, seq, s_device_id,
                                    destination, payload, length, s_key, s_key_length);
    if (frame_length == 0u) {
        return -1;
    }

    if (lr11xx_regmem_write_buffer8(&lr1121, buffer, LORA_FRAME_MAX) != 0) {
        return -1;
    }

    s_tx_pending = 1u;
    if (lr11xx_radio_set_tx(&lr1121, 0) != 0) {
        s_tx_pending = 0u;
        return -1;
    }

    s_status.tx_count++;
    return 0;
}

static void lora_handle_frame_locked(const lora_frame_t *frame, uint8_t *fire)
{
    const uint8_t *token = frame->payload;
    uint32_t token_value = 0u;

    if (frame->length >= 4u) {
        token_value = ((uint32_t)token[0] << 24) | ((uint32_t)token[1] << 16) |
                      ((uint32_t)token[2] << 8) | token[3];
    }

    s_status.last_seq = frame->seq;
    s_status.last_type = frame->type;
    s_status.last_len = 0u;
    memset(s_status.last, 0, sizeof(s_status.last));

    if (frame->type == LORA_FRAME_TYPE_ESTOP) {
        memcpy(s_status.last, "ESTOP", 5u);
        s_status.last_len = 5u;
        if ((frame->destination == s_device_id || frame->destination == LORA_BROADCAST) &&
            frame->length >= 4u && token_value == LORA_ESTOP_TOKEN) {
            uint32_t now = lora_now_ms();
            uint8_t duplicate = (s_last_estop_valid &&
                                 frame->source == s_last_estop_source &&
                                 frame->seq == s_last_estop_seq &&
                                 (now - s_last_estop_ms) < LORA_ESTOP_DEDUP_MS) ? 1u : 0u;

            s_last_estop_source = frame->source;
            s_last_estop_seq = frame->seq;
            s_last_estop_ms = now;
            s_last_estop_valid = 1u;

            if (!duplicate) {
                s_status.estop = 1u;
                s_status.estop_seq = (uint16_t)(((uint16_t)frame->source << 8) | frame->seq);
                *fire = 1u;
            }

            (void)lora_send_frame_locked(LORA_FRAME_TYPE_ACK, frame->seq, frame->source,
                                         token, 4u);
        }
    } else if (frame->type == LORA_FRAME_TYPE_ACK) {
        memcpy(s_status.last, "ACK", 3u);
        s_status.last_len = 3u;
        if (frame->destination == s_device_id && frame->length >= 4u &&
            token_value == LORA_ESTOP_TOKEN) {
            s_ack_seq = frame->seq;
            s_ack_ms = lora_now_ms();
            s_status.ack_count++;
        }
    } else if (frame->type == LORA_FRAME_TYPE_PING) {
        (void)lora_send_frame_locked(LORA_FRAME_TYPE_PONG, frame->seq, frame->source,
                                     NULL, 0u);
    } else if (frame->type == LORA_FRAME_TYPE_PONG) {
        if (frame->destination == s_device_id) {
            s_pong_seq = frame->seq;
            s_pong_ms = lora_now_ms();
        }
    } else if (frame->type == LORA_FRAME_TYPE_TEXT || frame->type == LORA_FRAME_TYPE_STATUS) {
        uint8_t copy = frame->length;
        if (copy > sizeof(s_status.last) - 1u) {
            copy = sizeof(s_status.last) - 1u;
        }
        if (copy > 0u) {
            memcpy(s_status.last, frame->payload, copy);
        }
        s_status.last_len = copy;
        s_status.text_rx_count++;
    } else if (frame->type == LORA_FRAME_TYPE_DATA) {
        uint32_t now = lora_now_ms();

        if (frame->length < 3u) {
            return;
        }

        uint8_t message_id = frame->payload[0];
        uint8_t index = frame->payload[1];
        uint8_t count = frame->payload[2];
        if (count == 0u || count > LORA_FRAG_MAX || index >= count) {
            return;
        }

        if (!s_rx_text.active || s_rx_text.source != frame->source ||
            s_rx_text.msg_id != message_id || s_rx_text.count != count ||
            (now - s_rx_text.last_ms) > LORA_RX_TEXT_TIMEOUT_MS) {
            memset(&s_rx_text, 0, sizeof(s_rx_text));
            s_rx_text.active = 1u;
            s_rx_text.source = frame->source;
            s_rx_text.msg_id = message_id;
            s_rx_text.count = count;
        }

        size_t offset = (size_t)index * LORA_FRAG_DATA_MAX;
        size_t chunk = frame->length - 3u;
        if (offset + chunk <= LORA_TEXT_MAX) {
            memcpy(&s_rx_text.text[offset], &frame->payload[3], chunk);
            s_rx_text.lengths[index] = (uint8_t)chunk;
            s_rx_text.mask |= (uint8_t)(1u << index);
        }
        s_rx_text.last_ms = now;

        uint8_t complete_mask = (uint8_t)((1u << count) - 1u);
        if (s_rx_text.mask == complete_mask) {
            size_t total = 0u;
            for (uint8_t i = 0; i < count; i++) {
                total += s_rx_text.lengths[i];
            }
            if (total > LORA_TEXT_MAX) {
                total = LORA_TEXT_MAX;
            }
            memset(s_status.last, 0, sizeof(s_status.last));
            memcpy(s_status.last, s_rx_text.text, total);
            s_status.last_len = (uint8_t)total;
            s_status.last_type = LORA_FRAME_TYPE_DATA;
            s_status.text_rx_count++;
            s_rx_text.active = 0u;
        }
    }
}

static void lora_task(void *argument)
{
    lr11xx_system_irq_mask_t irq = 0;

    (void)argument;

    if (lora_startup() != 0) {
        ESP_LOGE(LORA_APP_TAG, "radio init failed");
        vTaskDelete(NULL);
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.ready = 1u;
    s_tx_pending = 0u;
    xSemaphoreGive(s_lock);

    for (;;) {
        uint8_t fire = 0u;
        uint8_t restart_rx = 0u;

        irq = 0;
        xSemaphoreTake(s_lock, portMAX_DELAY);

        if (lr11xx_system_get_irq_status(&lr1121, &irq) == 0 && irq != 0u) {
            (void)lr11xx_system_clear_irq_status(&lr1121, irq);

            if ((irq & LR11XX_SYSTEM_IRQ_RX_DONE) != 0u) {
                lr11xx_radio_rx_buffer_status_t rx_status;
                if (lr11xx_radio_get_rx_buffer_status(&lr1121, &rx_status) == 0) {
                    uint8_t length = rx_status.pld_len_in_bytes;
                    uint8_t buffer[LORA_FRAME_MAX];

                    if (length > LORA_FRAME_MAX) {
                        length = LORA_FRAME_MAX;
                    }
                    if (lr11xx_regmem_read_buffer8(&lr1121, buffer,
                                                   rx_status.buffer_start_pointer,
                                                   length) == 0) {
                        lr11xx_radio_pkt_status_lora_t packet_status;
                        if (lr11xx_radio_get_lora_pkt_status(&lr1121, &packet_status) == 0) {
                            s_status.rssi = packet_status.rssi_pkt_in_dbm;
                            s_status.snr = packet_status.snr_pkt_in_db;
                        }

                        lora_frame_t frame;
                        if (lora_frame_parse(buffer, length, &frame, s_key, s_key_length) == 0) {
                            s_status.rx_count++;
                            s_status.last_rx_ms = lora_now_ms();
                            lora_handle_frame_locked(&frame, &fire);
                        }
                    }
                }
            }

            if ((irq & LR11XX_SYSTEM_IRQ_TX_DONE) != 0u) {
                s_tx_pending = 0u;
            }

            if ((irq & (LR11XX_SYSTEM_IRQ_RX_DONE | LR11XX_SYSTEM_IRQ_TIMEOUT |
                        LR11XX_SYSTEM_IRQ_CRC_ERROR | LR11XX_SYSTEM_IRQ_HEADER_ERROR |
                        LR11XX_SYSTEM_IRQ_TX_DONE)) != 0u) {
                restart_rx = 1u;
            }
        }

        if (s_tx_pending == 0u && restart_rx != 0u) {
            (void)lr11xx_radio_set_rx(&lr1121, LORA_RX_TIMEOUT_MS);
        }

        xSemaphoreGive(s_lock);

        if (fire != 0u && s_estop_callback != NULL) {
            s_estop_callback();
        }

        (void)xSemaphoreTake(s_irq_sem, pdMS_TO_TICKS(100));
    }
}

static void lora_device_id_init(void)
{
    uint8_t mac[6] = {0};

    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        s_device_id = (uint16_t)(((uint16_t)mac[4] << 8) | mac[5]);
    }
    if (s_device_id == 0u || s_device_id == 0xFFFFu) {
        s_device_id = 0x5250u;
    }
    s_status.device_id = s_device_id;
}

static void lora_load_key(void)
{
    nvs_handle_t handle;
    size_t length = sizeof(s_key);

    if (nvs_open("pmic", NVS_READONLY, &handle) == ESP_OK) {
        if (nvs_get_blob(handle, "lora_key", s_key, &length) == ESP_OK &&
            length >= 16u && length <= sizeof(s_key)) {
            s_key_length = length;
            s_key_provisioned = 1u;
        }
        nvs_close(handle);
    }
}

int lora_app_set_key(const uint8_t *key, size_t length)
{
    nvs_handle_t handle;

    if (key == NULL || length < 16u || length > sizeof(s_key) || s_lock == NULL) {
        return -1;
    }

    if (nvs_open("pmic", NVS_READWRITE, &handle) != ESP_OK) {
        return -1;
    }
    esp_err_t result = nvs_set_blob(handle, "lora_key", key, length);
    if (result == ESP_OK) {
        result = nvs_commit(handle);
    }
    nvs_close(handle);
    if (result != ESP_OK) {
        return -1;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    memcpy(s_key, key, length);
    s_key_length = length;
    s_key_provisioned = 1u;
    s_status.key_provisioned = 1u;
    xSemaphoreGive(s_lock);
    return 0;
}

uint8_t lora_app_key_provisioned(void)
{
    uint8_t provisioned;

    if (s_lock == NULL) {
        return s_key_provisioned;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    provisioned = s_key_provisioned;
    xSemaphoreGive(s_lock);
    return provisioned;
}

void lora_app_init(lora_estop_cb_t callback)
{
    s_estop_callback = callback;
    lora_device_id_init();
    lora_load_key();
    s_status.key_provisioned = s_key_provisioned;

    if (s_lock == NULL) {
        s_lock = xSemaphoreCreateMutex();
        if (s_lock == NULL) {
            ESP_LOGE(LORA_APP_TAG, "lock create failed");
            return;
        }
    }
    if (s_irq_sem == NULL) {
        s_irq_sem = xSemaphoreCreateBinary();
        if (s_irq_sem == NULL) {
            ESP_LOGE(LORA_APP_TAG, "irq semaphore create failed");
            return;
        }
    }

    if (xTaskCreate(lora_task, "lora", 6144, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(LORA_APP_TAG, "task create failed");
    }
}

static int lora_send_wait(uint8_t type, uint8_t seq, uint16_t destination,
                          const uint8_t *payload, uint8_t length)
{
    int sent = -1;

    for (uint8_t attempt = 0; attempt < 100u; attempt++) {
        xSemaphoreTake(s_lock, portMAX_DELAY);
        sent = lora_send_frame_locked(type, seq, destination, payload, length);
        xSemaphoreGive(s_lock);
        if (sent == 0) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (sent != 0) {
        return -1;
    }

    for (uint8_t wait = 0; wait < 100u; wait++) {
        uint8_t pending;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        pending = s_tx_pending;
        xSemaphoreGive(s_lock);
        if (!pending) {
            return 0;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    return -1;
}

int lora_app_send(const char *text)
{
    uint8_t payload[LORA_FRAME_MAX_PAYLOAD];
    size_t length;

    if (text == NULL || s_lock == NULL) {
        return -1;
    }

    length = strlen(text);
    if (length > LORA_TEXT_MAX) {
        length = LORA_TEXT_MAX;
    }

    if (length <= LORA_FRAME_MAX_PAYLOAD) {
        memset(payload, ' ', sizeof(payload));
        memcpy(payload, text, length);
        uint8_t seq = ++s_tx_seq;
        return lora_send_wait(LORA_FRAME_TYPE_TEXT, seq, LORA_BROADCAST,
                              payload, (uint8_t)length);
    }

    uint8_t count = (uint8_t)((length + LORA_FRAG_DATA_MAX - 1u) / LORA_FRAG_DATA_MAX);
    if (count > LORA_FRAG_MAX) {
        return -1;
    }
    uint8_t message_id = ++s_tx_seq;

    for (uint8_t index = 0; index < count; index++) {
        size_t offset = (size_t)index * LORA_FRAG_DATA_MAX;
        size_t chunk = length - offset;
        if (chunk > LORA_FRAG_DATA_MAX) {
            chunk = LORA_FRAG_DATA_MAX;
        }
        payload[0] = message_id;
        payload[1] = index;
        payload[2] = count;
        memcpy(&payload[3], text + offset, chunk);

        uint8_t seq = ++s_tx_seq;
        if (lora_send_wait(LORA_FRAME_TYPE_DATA, seq, LORA_BROADCAST,
                           payload, (uint8_t)(chunk + 3u)) != 0) {
            return -1;
        }
    }

    return 0;
}

int lora_app_send_estop(void)
{
    uint8_t token[4] = {
        (uint8_t)(LORA_ESTOP_TOKEN >> 24),
        (uint8_t)(LORA_ESTOP_TOKEN >> 16),
        (uint8_t)(LORA_ESTOP_TOKEN >> 8),
        (uint8_t)LORA_ESTOP_TOKEN,
    };

    if (s_lock == NULL) {
        return -1;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint8_t seq = ++s_tx_seq;
    s_ack_seq = 0u;
    s_ack_ms = 0u;
    xSemaphoreGive(s_lock);

    for (uint8_t attempt = 0; attempt < 3u; attempt++) {
        uint32_t start = lora_now_ms();

        xSemaphoreTake(s_lock, portMAX_DELAY);
        int sent = lora_send_frame_locked(LORA_FRAME_TYPE_ESTOP, seq, LORA_BROADCAST,
                                          token, sizeof(token));
        xSemaphoreGive(s_lock);

        if (sent != 0) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        while ((lora_now_ms() - start) < LORA_ACK_TIMEOUT_MS) {
            uint8_t acked;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            acked = (s_ack_seq == seq && s_ack_ms >= start) ? 1u : 0u;
            xSemaphoreGive(s_lock);
            if (acked) {
                return 0;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

    return -1;
}

int lora_app_ping(uint32_t *rtt_ms)
{
    if (s_lock == NULL) {
        return -1;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint8_t seq = ++s_tx_seq;
    s_pong_seq = 0u;
    s_pong_ms = 0u;
    xSemaphoreGive(s_lock);

    for (uint8_t attempt = 0; attempt < 3u; attempt++) {
        uint32_t start = lora_now_ms();
        int sent;

        xSemaphoreTake(s_lock, portMAX_DELAY);
        sent = lora_send_frame_locked(LORA_FRAME_TYPE_PING, seq, LORA_BROADCAST,
                                      NULL, 0u);
        xSemaphoreGive(s_lock);

        if (sent != 0) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        while ((lora_now_ms() - start) < LORA_ACK_TIMEOUT_MS) {
            uint8_t ponged;
            uint32_t pong_ms;

            xSemaphoreTake(s_lock, portMAX_DELAY);
            ponged = (s_pong_seq == seq && s_pong_ms >= start) ? 1u : 0u;
            pong_ms = s_pong_ms;
            xSemaphoreGive(s_lock);

            if (ponged) {
                if (rtt_ms != NULL) {
                    *rtt_ms = pong_ms - start;
                }
                return 0;
            }
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }

    return -1;
}

void lora_app_get_status(lora_status_t *status)
{
    if (status == NULL || s_lock == NULL) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    *status = s_status;
    xSemaphoreGive(s_lock);
}

uint8_t lora_app_is_estop(void)
{
    uint8_t estop;

    if (s_lock == NULL) {
        return 0u;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    estop = s_status.estop;
    xSemaphoreGive(s_lock);
    return estop;
}

void lora_app_clear_estop(void)
{
    if (s_lock == NULL) {
        return;
    }

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_status.estop = 0u;
    xSemaphoreGive(s_lock);
}
