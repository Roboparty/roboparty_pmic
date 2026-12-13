#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <esp_system.h>

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bms.h"
#include "board_esp32s3.h"
#include "eeprom.h"
#include "lora_app.h"
#include "pmic_core.h"
#include "pmic_ui.h"
#include "port_esp.h"

#define PMIC_FW_VERSION "0.7.0-esp32"
#define PMIC_OUTPUT_GRACE_MS 2000u
#define PMIC_SAMPLE_STALE_MS 2000u

static const char *TAG = "pmic";

typedef struct {
    pmic_measurements_t measurements;
    bms_status_t bms;
    uint32_t faults;
    uint32_t bms_age_ms;
    uint32_t sample_ms;
    uint32_t output_on_ms;
    uint32_t fault_count;
    uint32_t last_fault;
    uint8_t output_enabled;
    uint8_t estop;
} pmic_state_t;

typedef struct {
    uint8_t magic;
    uint8_t version;
    uint16_t count;
    uint32_t faults;
    uint32_t uptime_ms;
} fault_record_t;

#define FAULT_RECORD_ADDR 16u
#define FAULT_RECORD_MAGIC 0x46u
#define FAULT_RECORD_VERSION 1u
#define BMS_MASK_ADDR 32u
#define BMS_MASK_MAGIC 0x4Du
#define BMS_MASK_VERSION 1u

static pmic_state_t s_state;
static SemaphoreHandle_t s_state_lock;

static uint8_t s_ota_active;
static uint8_t s_ota_reboot;
static uint32_t s_ota_size;
static uint32_t s_ota_written;
static uint32_t s_ota_crc;
static uint32_t s_ota_expected_crc;
static const esp_partition_t *s_ota_partition;
static esp_ota_handle_t s_ota_handle;
static uint16_t s_bms_alarm_mask = 0xFFFFu;

static void host_sendf(const char *format, ...)
{
    char buffer[256];
    va_list args;
    int length;

    va_start(args, format);
    length = vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (length > 0) {
        if (length >= (int)sizeof(buffer)) {
            length = (int)sizeof(buffer) - 1;
        }
        (void)board_uart_write(BOARD_UART_HOST, (const uint8_t *)buffer, (size_t)length);
    }
}

static uint32_t state_now_ms(void)
{
    return (uint32_t)port_esp_uptime_ms();
}

static void state_take(void)
{
    (void)xSemaphoreTake(s_state_lock, portMAX_DELAY);
}

static void state_give(void)
{
    (void)xSemaphoreGive(s_state_lock);
}

static void state_refresh_locked(uint32_t now, uint8_t check_48v)
{
    uint32_t faults;

    s_state.bms_age_ms = s_state.bms.online ? (now - s_state.bms.updated_ms) : UINT32_MAX;
    faults = pmic_core_faults(&s_state.measurements,
                              s_state.bms.online,
                              (uint16_t)(s_state.bms.alarm & s_bms_alarm_mask),
                              s_state.bms_age_ms,
                              check_48v);
    if (s_state.estop) {
        faults |= PMIC_FAULT_ESTOP;
    }
    if (s_ota_active) {
        faults |= PMIC_FAULT_OTA;
    }
    s_state.faults = faults;
}

typedef struct {
    uint8_t magic;
    uint8_t version;
    uint16_t mask;
    uint16_t crc;
} bms_mask_record_t;

static uint16_t bms_mask_crc(const bms_mask_record_t *record)
{
    uint16_t crc = 0xFFFFu;
    const uint8_t *data = (const uint8_t *)record;

    for (size_t i = 0; i < 4u; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (uint8_t bit = 0; bit < 8u; bit++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }

    return crc;
}

static void load_bms_mask(void)
{
    bms_mask_record_t record;

    if (eeprom_read(BMS_MASK_ADDR, (uint8_t *)&record, sizeof(record)) == 0 &&
        record.magic == BMS_MASK_MAGIC &&
        record.version == BMS_MASK_VERSION &&
        record.crc == bms_mask_crc(&record)) {
        s_bms_alarm_mask = record.mask;
    }
}

static void save_bms_mask(void)
{
    bms_mask_record_t record = {
        .magic = BMS_MASK_MAGIC,
        .version = BMS_MASK_VERSION,
        .mask = s_bms_alarm_mask,
        .crc = 0u,
    };

    record.crc = bms_mask_crc(&record);
    (void)eeprom_write(BMS_MASK_ADDR, (const uint8_t *)&record, sizeof(record));
}

static void record_fault(uint32_t faults)
{
    fault_record_t record;

    if (eeprom_read(FAULT_RECORD_ADDR, (uint8_t *)&record, sizeof(record)) != 0 ||
        record.magic != FAULT_RECORD_MAGIC ||
        record.version != FAULT_RECORD_VERSION) {
        memset(&record, 0, sizeof(record));
        record.magic = FAULT_RECORD_MAGIC;
        record.version = FAULT_RECORD_VERSION;
    }

    record.count++;
    record.faults = faults;
    record.uptime_ms = state_now_ms();
    (void)eeprom_write(FAULT_RECORD_ADDR, (const uint8_t *)&record, sizeof(record));

    state_take();
    s_state.fault_count = record.count;
    s_state.last_fault = faults;
    state_give();
}

static void load_fault_record(void)
{
    fault_record_t record;

    if (eeprom_read(FAULT_RECORD_ADDR, (uint8_t *)&record, sizeof(record)) == 0 &&
        record.magic == FAULT_RECORD_MAGIC &&
        record.version == FAULT_RECORD_VERSION) {
        s_state.fault_count = record.count;
        s_state.last_fault = record.faults;
    }
}

static void clear_fault_record(void)
{
    fault_record_t record = {
        .magic = FAULT_RECORD_MAGIC,
        .version = FAULT_RECORD_VERSION,
        .count = 0u,
        .faults = 0u,
        .uptime_ms = 0u,
    };

    (void)eeprom_write(FAULT_RECORD_ADDR, (const uint8_t *)&record, sizeof(record));
    state_take();
    s_state.fault_count = 0u;
    s_state.last_fault = 0u;
    state_give();
}

static void clear_estop_state(void)
{
    lora_app_clear_estop();
    state_take();
    s_state.estop = 0u;
    state_refresh_locked(state_now_ms(), 0u);
    state_give();
}

static void on_lora_estop(void)
{
    if (s_state_lock == NULL) {
        return;
    }

    state_take();
    s_state.estop = 1u;
    s_state.output_enabled = 0u;
    s_state.output_on_ms = 0u;
    s_state.faults |= PMIC_FAULT_ESTOP;
    pmic_core_set_output(0u);
    state_give();

    record_fault(PMIC_FAULT_ESTOP);
    ESP_LOGW(TAG, "lora estop received");
}

static void pmic_task(void *argument)
{
    pmic_measurements_t measurements;

    (void)argument;

    for (;;) {
        uint32_t now;
        uint32_t faults;
        uint8_t output_enabled;
        uint8_t bms_online;
        uint8_t bms_soc;
        uint8_t trip = 0u;

        if (pmic_core_sample(&measurements) != 0) {
            ESP_LOGW(TAG, "sensor sample incomplete");
        }

        now = state_now_ms();

        state_take();
        s_state.measurements = measurements;
        s_state.sample_ms = now;
        s_state.output_enabled = pmic_core_output_enabled();

        {
            uint8_t check_48v = 0u;
            if (s_state.output_enabled &&
                (now - s_state.output_on_ms) >= PMIC_OUTPUT_GRACE_MS) {
                check_48v = 1u;
            }
            state_refresh_locked(now, check_48v);
            faults = s_state.faults;
            if (s_state.output_enabled && (faults & PMIC_FAULT_TRIP_MASK) != 0u) {
                pmic_core_set_output(0);
                s_state.output_enabled = 0u;
                s_state.output_on_ms = 0u;
                trip = 1u;
            }
        }
        output_enabled = s_state.output_enabled;
        bms_online = s_state.bms.online;
        bms_soc = s_state.bms.soc;
        state_give();

        if (trip) {
            record_fault(faults);
            ESP_LOGW(TAG, "48V output tripped faults=0x%08lx", (unsigned long)faults);
        }

        ESP_LOGI(TAG,
                 "v48=%.2fV v5=%.2fV temp=%.1fC out=%u faults=0x%08lx bms=%u soc=%u",
                 measurements.v48, measurements.v5, measurements.temperature,
                 (unsigned)output_enabled, (unsigned long)faults,
                 (unsigned)bms_online, (unsigned)bms_soc);

        vTaskDelay(pdMS_TO_TICKS(CONFIG_BMS_POLL_INTERVAL_MS));
    }
}

static void bms_task(void *argument)
{
    (void)argument;

    (void)bms_init();

    for (;;) {
        bms_status_t status;
        int result = bms_poll();

        if (result == 0) {
            bms_get_status(&status);
            state_take();
            s_state.bms = status;
            state_give();

            ESP_LOGI(TAG, "bms V=%umV I=%ldmA SOC=%u%% T=%dC cell=%u/%umV",
                     status.pack_mv, (long)status.current_ma, status.soc,
                     status.temp_c, status.cell_min_mv, status.cell_max_mv);
        } else {
            state_take();
            s_state.bms.online = false;
            state_give();
            ESP_LOGW(TAG, "bms offline");
        }

        vTaskDelay(pdMS_TO_TICKS(CONFIG_BMS_POLL_INTERVAL_MS));
    }
}

static void host_out_enable(int enable)
{
    uint32_t now;
    uint32_t faults;
    uint32_t age;
    uint8_t output;

    state_take();

    if (enable) {
        now = state_now_ms();
        age = (s_state.sample_ms != 0u) ? (now - s_state.sample_ms) : UINT32_MAX;
        state_refresh_locked(now, 0u);
        faults = s_state.faults;
        if (age > PMIC_SAMPLE_STALE_MS) {
            faults |= PMIC_FAULT_SAMPLE_STALE;
        }

        if (pmic_core_output_allowed(faults)) {
            pmic_core_set_output(1u);
            s_state.output_on_ms = now;
        } else {
            pmic_core_set_output(0u);
            s_state.output_on_ms = 0u;
        }
        s_state.faults = faults;
    } else {
        pmic_core_set_output(0u);
        s_state.output_on_ms = 0u;
        faults = s_state.faults;
    }

    s_state.output_enabled = pmic_core_output_enabled();
    output = s_state.output_enabled;
    state_give();

    host_sendf("OUT:%u;FAULT:%lu;", (unsigned)output, (unsigned long)faults);
}

static void host_send_sys_info(void)
{
    pmic_state_t state;
    lora_status_t lora;
    uint32_t uptime;
    long bms_age;

    state_take();
    state = s_state;
    state_give();
    lora_app_get_status(&lora);

    uptime = state_now_ms();
    bms_age = state.bms.online ? (long)state.bms_age_ms : -1L;

    host_sendf("FW_VER:%s;UPTIME:%lu;", PMIC_FW_VERSION, (unsigned long)uptime);
    host_sendf("V48:%.2fV;V5:%.2fV;TEMP:%.1fC;", state.measurements.v48,
               state.measurements.v5, state.measurements.temperature);
    host_sendf("OUT:%u;FAULT:%lu;ESTOP:%u;", (unsigned)state.output_enabled,
               (unsigned long)state.faults, (unsigned)state.estop);
    host_sendf("BMS:%u;BMS_AGE:%ld;SOC:%u;ALARM:%u;BMS_MASK:%04X;PROTECT:%lu;",
               (unsigned)state.bms.online, bms_age, (unsigned)state.bms.soc,
               (unsigned)state.bms.alarm, (unsigned)s_bms_alarm_mask,
               (unsigned long)state.bms.protect_status);
    host_sendf("FAULT_CNT:%lu;LAST_FAULT:%08lX;",
               (unsigned long)state.fault_count, (unsigned long)state.last_fault);
    host_sendf("LORA:%u;LORA_ID:%04X;LORA_RX:%lu;LORA_TX:%lu;LORA_ACK:%lu;OTA:%u;"
               "PAGE:%u;RGB:%u;",
               (unsigned)lora.ready, (unsigned)lora.device_id,
               (unsigned long)lora.rx_count, (unsigned long)lora.tx_count,
               (unsigned long)lora.ack_count, (unsigned)s_ota_active,
               (unsigned)pmic_ui_page(), (unsigned)pmic_ui_rgb_mode());
    host_sendf("WS:%u;", (unsigned)pmic_ui_ws2812_count());
}

static void host_send_measurements(void)
{
    pmic_state_t state;
    uint8_t valid;

    state_take();
    state = s_state;
    state_give();

    valid = (uint8_t)((state.measurements.v48_ok ? 4u : 0u) |
                      (state.measurements.v5_ok ? 2u : 0u) |
                      (state.measurements.temp_ok ? 1u : 0u));

    host_sendf("V48:%.2fV;V5:%.2fV;TEMP:%.1fC;VALID:%u;OUT:%u;FAULT:%lu;",
               state.measurements.v48, state.measurements.v5,
               state.measurements.temperature, (unsigned)valid,
               (unsigned)state.output_enabled, (unsigned long)state.faults);
}

static void host_send_bms_info(void)
{
    pmic_state_t state;

    state_take();
    state = s_state;
    state_give();

    host_sendf("BMS:%u;SOC:%u;PACK:%umV;CURRENT:%ldmA;TEMP:%dC;",
               (unsigned)state.bms.online, (unsigned)state.bms.soc,
               (unsigned)state.bms.pack_mv, (long)state.bms.current_ma,
               (int)state.bms.temp_c);
    host_sendf("CELL_MIN:%umV;CELL_MAX:%umV;ALARM:%u;PROTECT:%lu;PROTECT2:%u;CYCLES:%u;"
               "SOH:%u;SW:%u;HW:%u;REMAIN:%umAh;CAP:%umAh;",
               (unsigned)state.bms.cell_min_mv, (unsigned)state.bms.cell_max_mv,
               (unsigned)state.bms.alarm, (unsigned long)state.bms.protect_status,
               (unsigned)state.bms.protect2, (unsigned)state.bms.cycles,
               (unsigned)state.bms.soh, (unsigned)state.bms.sw_version,
               (unsigned)state.bms.hw_version, (unsigned)state.bms.remain_mah,
               (unsigned)state.bms.cap_mah);
}

static void hex_encode(const uint8_t *data, size_t length, char *text, size_t max);

static void host_send_bms_raw(void)
{
    uint8_t raw[96];
    char hex[193];
    size_t length = 0u;

    if (bms_get_raw(raw, sizeof(raw), &length) != 0 || length == 0u) {
        host_sendf("BMS_RAW:0;");
        return;
    }

    hex_encode(raw, length, hex, sizeof(hex));
    host_sendf("BMS_RAW:%u:%s;", (unsigned)length, hex);
}

static void host_send_bms_cells(void)
{
    pmic_state_t state;

    state_take();
    state = s_state;
    state_give();

    if (state.bms.cell_count == 0u) {
        host_sendf("CELLS:0;");
        return;
    }
    host_sendf("CELLS:%u:", (unsigned)state.bms.cell_count);
    for (uint8_t i = 0; i < state.bms.cell_count && i < 13u; i++) {
        host_sendf("%u,", (unsigned)state.bms.cell_mv[i]);
    }
    host_sendf(";");
}

static void host_send_lora_info(void)
{
    lora_status_t lora;
    char last[33];
    size_t copy;
    long age;

    lora_app_get_status(&lora);
    copy = lora.last_len;
    if (copy > sizeof(last) - 1u) {
        copy = sizeof(last) - 1u;
    }
    memset(last, 0, sizeof(last));
    memcpy(last, lora.last, copy);
    for (char *p = last; *p != '\0'; p++) {
        if (*p == ';' || *p == '\r' || *p == '\n' ||
            (unsigned char)*p < 0x20u || (unsigned char)*p > 0x7Eu) {
            *p = '.';
        }
    }

    age = (lora.rx_count > 0u) ? (long)(state_now_ms() - lora.last_rx_ms) : -1L;
    host_sendf("LORA:%u;ID:%04X;KEY:%u;ESTOP:%u;RX:%lu;TX:%lu;ACK:%lu;TEXT:%lu;"
               "RSSI:%d;SNR:%d;SEQ:%u;TYPE:%u;LAST_LEN:%u;AGE:%ld;LAST:%s;",
               (unsigned)lora.ready, (unsigned)lora.device_id,
               (unsigned)lora.key_provisioned, (unsigned)lora.estop,
               (unsigned long)lora.rx_count, (unsigned long)lora.tx_count,
               (unsigned long)lora.ack_count, (unsigned long)lora.text_rx_count,
               (int)lora.rssi, (int)lora.snr, (unsigned)lora.last_seq,
               (unsigned)lora.last_type, (unsigned)lora.last_len, age, last);
}

static void host_send_lora_last(void)
{
    lora_status_t lora;
    char last[LORA_TEXT_MAX + 1u];
    size_t length;

    lora_app_get_status(&lora);
    length = lora.last_len;
    if (length > sizeof(last) - 1u) {
        length = sizeof(last) - 1u;
    }
    memset(last, 0, sizeof(last));
    memcpy(last, lora.last, length);
    for (char *p = last; *p != '\0'; p++) {
        if (*p == ';' || *p == '\r' || *p == '\n' ||
            (unsigned char)*p < 0x20u || (unsigned char)*p > 0x7Eu) {
            *p = '.';
        }
    }

    host_sendf("LAST:%u:%s;", (unsigned)length, last);
}

static char *trim(char *text)
{
    char *end;

    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') {
        text++;
    }

    end = text + strlen(text);
    while (end > text) {
        char last = end[-1];
        if (last != ' ' && last != '\t' && last != '\r' && last != '\n') {
            break;
        }
        end--;
    }
    *end = '\0';

    return text;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int hex_decode(const char *text, uint8_t *data, size_t max)
{
    size_t length = strlen(text);
    size_t count = 0u;

    if ((length & 1u) != 0u) {
        return -1;
    }

    for (size_t i = 0; i < length; i += 2u) {
        int high = hex_value(text[i]);
        int low = hex_value(text[i + 1u]);
        if (high < 0 || low < 0 || count >= max) {
            return -1;
        }
        data[count++] = (uint8_t)((high << 4) | low);
    }

    return (int)count;
}

static void hex_encode(const uint8_t *data, size_t length, char *text, size_t max)
{
    static const char digits[] = "0123456789ABCDEF";
    size_t offset = 0u;

    for (size_t i = 0; i < length && offset + 2u < max; i++) {
        text[offset++] = digits[data[i] >> 4];
        text[offset++] = digits[data[i] & 0x0Fu];
    }
    text[offset] = '\0';
}

static int parse_values(const char *text, long *values, size_t count)
{
    const char *cursor = text;

    for (size_t i = 0; i < count; i++) {
        char *end = NULL;
        values[i] = strtol(cursor, &end, 0);
        if (end == cursor) {
            return -1;
        }
        cursor = end;
        if (i + 1u < count) {
            if (*cursor != ',') {
                return -1;
            }
            cursor++;
        }
    }

    return 0;
}

static void host_eeprom_read(const char *argument)
{
    long values[2];
    uint8_t data[32];
    char hex[65];

    if (parse_values(argument, values, 2u) != 0 ||
        values[0] < 0 || values[0] > 2047 ||
        values[1] <= 0 || values[1] > (long)sizeof(data)) {
        host_sendf("ERR:EEPROM_READ;");
        return;
    }

    if (eeprom_read((uint16_t)values[0], data, (size_t)values[1]) != 0) {
        host_sendf("EE:0;");
        return;
    }

    hex_encode(data, (size_t)values[1], hex, sizeof(hex));
    host_sendf("EE:%ld:%s;", values[0], hex);
}

static void host_eeprom_write(const char *argument)
{
    char buffer[96];
    char *comma;
    long address;
    uint8_t data[32];
    int length;

    strncpy(buffer, argument, sizeof(buffer) - 1u);
    buffer[sizeof(buffer) - 1u] = '\0';
    comma = strchr(buffer, ',');
    if (comma == NULL) {
        host_sendf("ERR:EEPROM_WRITE;");
        return;
    }
    *comma = '\0';

    char *end = NULL;
    char *text = trim(buffer);
    address = strtol(text, &end, 0);
    length = hex_decode(trim(comma + 1), data, sizeof(data));
    if (end == text || address < 0 || address > 2047 || length <= 0) {
        host_sendf("ERR:EEPROM_WRITE;");
        return;
    }

    host_sendf("EE_W:%u;", eeprom_write((uint16_t)address, data, (size_t)length) == 0 ? 1u : 0u);
}

static uint32_t ota_crc32_update(uint32_t crc, const uint8_t *data, size_t length)
{
    crc = ~crc;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (uint8_t bit = 0; bit < 8u; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static void ota_abort_internal(void)
{
    if (s_ota_active) {
        (void)esp_ota_abort(s_ota_handle);
    }
    s_ota_active = 0u;
    s_ota_reboot = 0u;
    s_ota_size = 0u;
    s_ota_written = 0u;
    s_ota_crc = 0u;
    s_ota_expected_crc = 0u;
    s_ota_partition = NULL;
}

static void host_ota_begin(const char *argument)
{
    char buffer[64];
    char *comma;
    char *end = NULL;
    unsigned long size;
    unsigned long crc;
    const esp_partition_t *partition;

    if (s_ota_active) {
        ota_abort_internal();
    }

    strncpy(buffer, argument, sizeof(buffer) - 1u);
    buffer[sizeof(buffer) - 1u] = '\0';
    comma = strchr(buffer, ',');
    if (comma == NULL) {
        host_sendf("OTA_ERR;");
        return;
    }
    *comma = '\0';

    char *text = trim(buffer);
    size = strtoul(text, &end, 0);
    if (end == text || size == 0u) {
        host_sendf("OTA_ERR;");
        return;
    }
    text = trim(comma + 1);
    crc = strtoul(text, &end, 0);
    if (end == text) {
        host_sendf("OTA_ERR;");
        return;
    }

    partition = esp_ota_get_next_update_partition(NULL);
    if (partition == NULL || size > partition->size) {
        host_sendf("OTA_ERR;");
        return;
    }

    state_take();
    pmic_core_set_output(0u);
    s_state.output_enabled = 0u;
    s_state.output_on_ms = 0u;
    state_give();

    s_ota_partition = partition;
    s_ota_size = (uint32_t)size;
    s_ota_expected_crc = (uint32_t)crc;
    s_ota_written = 0u;
    s_ota_crc = 0u;

    if (esp_ota_begin(partition, OTA_WITH_SEQUENTIAL_WRITES, &s_ota_handle) != ESP_OK) {
        s_ota_partition = NULL;
        host_sendf("OTA_ERR;");
        return;
    }

    s_ota_active = 1u;
    host_sendf("OTA_READY;");
}

static void host_ota_data(const char *argument)
{
    char buffer[256];
    char *comma;
    long offset;
    uint8_t data[96];
    int length;
    esp_err_t result;

    if (!s_ota_active) {
        host_sendf("OTA_ERR;");
        return;
    }

    strncpy(buffer, argument, sizeof(buffer) - 1u);
    buffer[sizeof(buffer) - 1u] = '\0';
    comma = strchr(buffer, ',');
    if (comma == NULL) {
        ota_abort_internal();
        host_sendf("OTA_ERR;");
        return;
    }
    *comma = '\0';

    char *text = trim(buffer);
    char *end = NULL;
    offset = strtol(text, &end, 0);
    length = hex_decode(trim(comma + 1), data, sizeof(data));
    if (end == text || offset < 0 || (uint32_t)offset != s_ota_written || length <= 0 ||
        s_ota_written + (uint32_t)length > s_ota_size) {
        ota_abort_internal();
        host_sendf("OTA_ERR;");
        return;
    }

    result = esp_ota_write(s_ota_handle, data, (size_t)length);
    if (result != ESP_OK) {
        ota_abort_internal();
        host_sendf("OTA_ERR;");
        return;
    }

    s_ota_crc = ota_crc32_update(s_ota_crc, data, (size_t)length);
    s_ota_written += (uint32_t)length;
    host_sendf("OTA_ACK:%lu;", (unsigned long)s_ota_written);
}

static void host_ota_end(void)
{
    esp_err_t result;

    if (!s_ota_active || s_ota_written != s_ota_size ||
        s_ota_crc != s_ota_expected_crc) {
        ota_abort_internal();
        host_sendf("OTA_ERR;");
        return;
    }

    result = esp_ota_end(s_ota_handle);
    s_ota_active = 0u;
    if (result != ESP_OK) {
        s_ota_partition = NULL;
        host_sendf("OTA_ERR;");
        return;
    }

    if (esp_ota_set_boot_partition(s_ota_partition) != ESP_OK) {
        s_ota_partition = NULL;
        host_sendf("OTA_ERR;");
        return;
    }

    s_ota_reboot = 1u;
    host_sendf("OTA_DONE;");
}

static void host_ota_abort(void)
{
    ota_abort_internal();
    host_sendf("OTA_ABORTED;");
}

static void host_ota_status(void)
{
    host_sendf("OTA:%u;SIZE:%lu;WRITTEN:%lu;CRC:%08lX;",
               (unsigned)s_ota_active, (unsigned long)s_ota_size,
               (unsigned long)s_ota_written, (unsigned long)s_ota_crc);
}

static void host_send_fault_log(void)
{
    uint32_t count;
    uint32_t last;

    state_take();
    count = s_state.fault_count;
    last = s_state.last_fault;
    state_give();
    host_sendf("FAULT_CNT:%lu;LAST_FAULT:%08lX;", (unsigned long)count,
               (unsigned long)last);
}

static void host_send_health(void)
{
    pmic_state_t state;
    lora_status_t lora;
    uint32_t now;

    state_take();
    state = s_state;
    state_give();
    lora_app_get_status(&lora);
    now = state_now_ms();

    host_sendf("HEALTH:1;UPTIME:%lu;HEAP:%lu;MIN_HEAP:%lu;",
               (unsigned long)now, (unsigned long)esp_get_free_heap_size(),
               (unsigned long)esp_get_minimum_free_heap_size());
    host_sendf("SAMPLE_AGE:%lu;BMS_AGE:%lu;FAULT:0x%08lX;OTA:%u;LORA:%u;",
               (unsigned long)(state.sample_ms ? (now - state.sample_ms) : now),
               (unsigned long)(state.bms.online ? state.bms_age_ms : 0u),
               (unsigned long)state.faults, (unsigned)s_ota_active,
               (unsigned)lora.ready);
}

static void host_send_sn(void)
{
    uint8_t mac[6] = {0};

    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) != ESP_OK) {
        host_sendf("SN:NA;");
        return;
    }

    host_sendf("SN:%02X%02X%02X%02X%02X%02X;",
               mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

static void host_send_proto_info(void)
{
    host_sendf("PROTO:3;FW_VER:%s;OTA:1;LORA_V3:1;HMAC:1;", PMIC_FW_VERSION);
}

static void host_handle_command(char *line)
{
    char *name;
    char *argument;
    char *colon;

    line = trim(line);
    if (*line == '\0') {
        return;
    }

    colon = strchr(line, ':');
    if (colon != NULL) {
        *colon = '\0';
        name = trim(line);
        argument = trim(colon + 1);
    } else {
        name = line;
        argument = line + strlen(line);
    }

    if (strcmp(name, "SYS_INFO") == 0) {
        host_send_sys_info();
    } else if (strcmp(name, "MEAS") == 0) {
        host_send_measurements();
    } else if (strcmp(name, "BMS_INFO") == 0 || strcmp(name, "BMS") == 0) {
        host_send_bms_info();
    } else if (strcmp(name, "BMS_CELLS") == 0) {
        host_send_bms_cells();
    } else if (strcmp(name, "BMS_RAW") == 0) {
        host_send_bms_raw();
    } else if (strcmp(name, "BMS_MASK") == 0) {
        char *end = NULL;
        long value = strtol(argument, &end, 0);
        if (end == argument || value < 0 || value > 0xFFFF) {
            host_sendf("ERR:BMS_MASK;");
        } else {
            s_bms_alarm_mask = (uint16_t)value;
            save_bms_mask();
            host_sendf("BMS_MASK:%04X;", (unsigned)s_bms_alarm_mask);
        }
    } else if (strcmp(name, "LORA_INFO") == 0) {
        host_send_lora_info();
    } else if (strcmp(name, "LORA_LAST") == 0) {
        host_send_lora_last();
    } else if (strcmp(name, "LORA_PING") == 0) {
        uint32_t rtt = 0u;
        if (lora_app_ping(&rtt) == 0) {
            host_sendf("LORA_PING:%lu;", (unsigned long)rtt);
        } else {
            host_sendf("LORA_PING:0;");
        }
    } else if (strcmp(name, "LORA_TX") == 0) {
        host_sendf("LORA_TX:%u;", lora_app_send(argument) == 0 ? 1u : 0u);
    } else if (strcmp(name, "LORA_ESTOP") == 0) {
        host_sendf("LORA_ESTOP:%u;", lora_app_send_estop() == 0 ? 1u : 0u);
    } else if (strcmp(name, "LORA_KEY") == 0) {
        uint8_t key[32];
        int length = hex_decode(argument, key, sizeof(key));
        if (length < 16 || length > 32 || lora_app_set_key(key, (size_t)length) != 0) {
            host_sendf("ERR:LORA_KEY;");
        } else {
            host_sendf("LORA_KEY:1;");
        }
    } else if (strcmp(name, "LORA_KEY_INFO") == 0) {
        host_sendf("LORA_KEY:%u;", (unsigned)lora_app_key_provisioned());
    } else if (strcmp(name, "LORA_ESTOP_CLR") == 0) {
        clear_estop_state();
        host_sendf("ESTOP:0;");
    } else if (strcmp(name, "OUT_EN") == 0) {
        long value = strtol(argument, NULL, 0);
        if (value == 0 || value == 1) {
            host_out_enable((int)value);
        } else {
            host_sendf("ERR:OUT_EN;");
        }
    } else if (strcmp(name, "OUT_STATE") == 0) {
        uint8_t output;
        uint32_t faults;
        state_take();
        output = s_state.output_enabled;
        faults = s_state.faults;
        state_give();
        host_sendf("OUT:%u;FAULT:%lu;", (unsigned)output, (unsigned long)faults);
    } else if (strcmp(name, "EEPROM_READ") == 0) {
        host_eeprom_read(argument);
    } else if (strcmp(name, "EEPROM_WRITE") == 0) {
        host_eeprom_write(argument);
    } else if (strcmp(name, "OTA_BEGIN") == 0) {
        host_ota_begin(argument);
    } else if (strcmp(name, "OTA_DATA") == 0) {
        host_ota_data(argument);
    } else if (strcmp(name, "OTA_END") == 0) {
        host_ota_end();
        if (s_ota_reboot) {
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }
    } else if (strcmp(name, "OTA_ABORT") == 0) {
        host_ota_abort();
    } else if (strcmp(name, "OTA_STATUS") == 0) {
        host_ota_status();
    } else if (strcmp(name, "FAULT_LOG") == 0) {
        host_send_fault_log();
    } else if (strcmp(name, "FAULT_CLR") == 0) {
        clear_fault_record();
        host_send_fault_log();
    } else if (strcmp(name, "REBOOT") == 0) {
        if (strcmp(argument, "1") == 0) {
            host_sendf("REBOOT;");
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
        } else {
            host_sendf("ERR:REBOOT;");
        }
    } else if (strcmp(name, "HEALTH") == 0) {
        host_send_health();
    } else if (strcmp(name, "SN_GET") == 0) {
        host_send_sn();
    } else if (strcmp(name, "PROTO_INFO") == 0) {
        host_send_proto_info();
    } else if (strcmp(name, "OLED_PAGE") == 0) {
        long value = strtol(argument, NULL, 0);
        if (value < 0 || value >= (long)PMIC_UI_PAGES) {
            host_sendf("ERR:OLED_PAGE;");
        } else {
            pmic_ui_set_page((uint8_t)value);
            host_sendf("PAGE:%u;", (unsigned)pmic_ui_page());
        }
    } else if (strcmp(name, "OLED_INFO") == 0) {
        host_sendf("OLED:1;PAGE:%u;", (unsigned)pmic_ui_page());
    } else if (strcmp(name, "RGB") == 0) {
        long values[3];
        if (parse_values(argument, values, 3u) != 0) {
            host_sendf("ERR:RGB;");
        } else {
            uint8_t r = (uint8_t)(values[0] < 0 ? 0 : (values[0] > 255 ? 255 : values[0]));
            uint8_t g = (uint8_t)(values[1] < 0 ? 0 : (values[1] > 255 ? 255 : values[1]));
            uint8_t b = (uint8_t)(values[2] < 0 ? 0 : (values[2] > 255 ? 255 : values[2]));
            pmic_ui_set_rgb(r, g, b);
            host_sendf("RGB:%u,%u,%u;", (unsigned)r, (unsigned)g, (unsigned)b);
        }
    } else if (strcmp(name, "RGB_MODE") == 0) {
        long value = strtol(argument, NULL, 0);
        if (value < 0 || value > (long)PMIC_UI_RGB_OFF) {
            host_sendf("ERR:RGB_MODE;");
        } else {
            pmic_ui_set_rgb_mode((uint8_t)value);
            host_sendf("RGB_MODE:%u;", (unsigned)pmic_ui_rgb_mode());
        }
    } else if (strcmp(name, "RGB_STATE") == 0) {
        host_sendf("RGB_MODE:%u;", (unsigned)pmic_ui_rgb_mode());
    } else if (strcmp(name, "WS2812") == 0) {
        long value = strtol(argument, NULL, 0);
        if (value < 1 || value > 32) {
            host_sendf("ERR:WS2812;");
        } else {
            pmic_ui_set_ws2812_count((uint8_t)value);
            host_sendf("WS:%u;", (unsigned)pmic_ui_ws2812_count());
        }
    } else if (strcmp(name, "WS2812_STATE") == 0) {
        host_sendf("WS:%u;", (unsigned)pmic_ui_ws2812_count());
    } else if (strcmp(name, "BTN_INFO") == 0) {
        host_sendf("BTN1:%u;BTN2:%u;",
                   board_gpio_read(BOARD_PIN_BUTTON_1) == 0 ? 1u : 0u,
                   board_gpio_read(BOARD_PIN_BUTTON_2) == 0 ? 1u : 0u);
    } else if (strcmp(name, "FW_VER") == 0) {
        host_sendf("FW_VER:%s;", PMIC_FW_VERSION);
    } else if (strcmp(name, "HELP") == 0) {
        host_sendf("CMD:SYS_INFO,MEAS,BMS_INFO,BMS_CELLS,BMS_RAW,LORA_INFO,LORA_LAST,LORA_PING,LORA_TX,"
                   "LORA_ESTOP,LORA_KEY,LORA_KEY_INFO,LORA_ESTOP_CLR,OUT_EN,OUT_STATE,"
                   "EEPROM_READ,EEPROM_WRITE,OTA_BEGIN,OTA_DATA,OTA_END,OTA_ABORT,"
                   "OTA_STATUS,FAULT_LOG,FAULT_CLR,BMS_MASK,SN_GET,PROTO_INFO,"
                   "REBOOT,OLED_PAGE,OLED_INFO,RGB,RGB_MODE,RGB_STATE,WS2812,"
                   "WS2812_STATE,BTN_INFO,FW_VER;");
    } else {
        host_sendf("ERR:%s;", name);
    }
}

static void host_task(void *argument)
{
    char line[256];
    size_t length = 0u;

    (void)argument;

    for (;;) {
        uint8_t byte;

        if (board_uart_read(BOARD_UART_HOST, &byte, 1, 20) != 1) {
            continue;
        }

        if (byte == ';' || byte == '\n') {
            line[length] = '\0';
            host_handle_command(line);
            length = 0u;
        } else if (byte != '\r') {
            if (length < sizeof(line) - 1u) {
                line[length++] = (char)byte;
            } else {
                length = 0u;
            }
        }
    }
}

static void ui_task(void *argument)
{
    uint32_t last_render = 0u;

    (void)argument;

    for (;;) {
        uint8_t events = pmic_ui_poll_buttons();

        if ((events & PMIC_UI_BTN1_SHORT) != 0u) {
            pmic_ui_next_page();
            ESP_LOGI(TAG, "btn1 page=%u", (unsigned)pmic_ui_page());
        }
        if ((events & PMIC_UI_BTN2_SHORT) != 0u) {
            uint8_t mode = pmic_ui_rgb_mode();
            mode = (mode >= PMIC_UI_RGB_OFF) ? PMIC_UI_RGB_AUTO : (uint8_t)(mode + 1u);
            pmic_ui_set_rgb_mode(mode);
            ESP_LOGI(TAG, "btn2 rgb_mode=%u", (unsigned)mode);
        }
        if ((events & PMIC_UI_BTN1_LONG) != 0u) {
            clear_estop_state();
            ESP_LOGW(TAG, "btn1 long: cleared estop");
        }
        if ((events & PMIC_UI_BTN2_LONG) != 0u) {
            (void)lora_app_send("STATUS");
            ESP_LOGI(TAG, "btn2 long: sent status");
        }

        {
            uint32_t now = state_now_ms();
            if (last_render == 0u || (now - last_render) >= 500u) {
                pmic_ui_status_t ui;
                lora_status_t lora;

                memset(&ui, 0, sizeof(ui));
                state_take();
                ui.v48 = s_state.measurements.v48;
                ui.v5 = s_state.measurements.v5;
                ui.temperature = s_state.measurements.temperature;
                ui.faults = s_state.faults;
                ui.bms_age_ms = s_state.bms_age_ms;
                ui.pack_mv = s_state.bms.pack_mv;
                ui.current_ma = s_state.bms.current_ma;
                ui.cell_min_mv = s_state.bms.cell_min_mv;
                ui.cell_max_mv = s_state.bms.cell_max_mv;
                ui.output_on = s_state.output_enabled;
                ui.bms_online = s_state.bms.online;
                ui.soc = s_state.bms.soc;
                ui.estop = s_state.estop;
                state_give();

                lora_app_get_status(&lora);
                ui.lora_ready = lora.ready;
                ui.estop = (uint8_t)(ui.estop || lora.estop);
                ui.lora_rx = lora.rx_count;
                ui.lora_tx = lora.tx_count;
                pmic_ui_render(&ui);
                last_render = now;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void app_main(void)
{
    esp_err_t result;

    ESP_LOGI(TAG, "boot fw=%s", PMIC_FW_VERSION);

    result = port_esp_init();
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "port init failed: %s", esp_err_to_name(result));
    }

    board_init();
    pmic_core_set_output(0u);

    s_state_lock = xSemaphoreCreateMutex();
    if (s_state_lock == NULL) {
        ESP_LOGE(TAG, "state lock create failed");
        return;
    }

    pmic_ui_init();
    load_fault_record();
    load_bms_mask();

    if (xTaskCreate(pmic_task, "pmic", 6144, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "pmic task create failed");
    }
    if (xTaskCreate(bms_task, "bms", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "bms task create failed");
    }
    if (xTaskCreate(host_task, "host", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "host task create failed");
    }
    if (xTaskCreate(ui_task, "ui", 4096, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "ui task create failed");
    }

    lora_app_init(on_lora_estop);

    vTaskDelay(pdMS_TO_TICKS(5000));
    state_take();
    uint32_t sample_ms = s_state.sample_ms;
    state_give();
    if (sample_ms == 0u) {
        ESP_LOGE(TAG, "health check failed: pmic task not running");
    } else if (esp_ota_mark_app_valid_cancel_rollback() != ESP_OK) {
        ESP_LOGI(TAG, "ota rollback not pending");
    }
}
