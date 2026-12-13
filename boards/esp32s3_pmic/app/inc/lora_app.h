#ifndef LORA_APP_H
#define LORA_APP_H

#include <stddef.h>
#include <stdint.h>

#define LORA_ESTOP_TOKEN 0x52504D31u
#define LORA_TEXT_MAX 128u

typedef void (*lora_estop_cb_t)(void);

typedef struct {
    uint8_t ready;
    uint8_t estop;
    int8_t rssi;
    int8_t snr;
    uint32_t rx_count;
    uint32_t tx_count;
    uint32_t ack_count;
    uint32_t text_rx_count;
    uint32_t last_rx_ms;
    uint16_t device_id;
    uint8_t last_seq;
    uint8_t last_type;
    uint8_t key_provisioned;
    uint8_t last_len;
    uint16_t estop_seq;
    char last[LORA_TEXT_MAX + 1u];
} lora_status_t;

void lora_app_init(lora_estop_cb_t callback);
int lora_app_send(const char *text);
int lora_app_send_estop(void);
int lora_app_ping(uint32_t *rtt_ms);
int lora_app_set_key(const uint8_t *key, size_t length);
uint8_t lora_app_key_provisioned(void);
void lora_app_get_status(lora_status_t *status);
uint8_t lora_app_is_estop(void);
void lora_app_clear_estop(void);

#endif
