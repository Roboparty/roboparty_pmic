#include <errno.h>
#include <stdint.h>
#include <zephyr/device.h>
#include <zephyr/drivers/eeprom.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/hwinfo.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "app_charge_policy.h"
#include "cli.h"
#include "hex.h"
#include "scud_bms.h"
#include "tmp112_decode.h"

#define PMIC_IO DT_NODELABEL(pmic_io)
#define PMIC_EEPROM_HEADER_LEN 16U
#define CONSOLE_LINE_MAX 48U
#define CONSOLE_STACK_SIZE 2048U
#define PMIC_FIRMWARE_NAME "rpo-nrf5340-pmic"
#define PMIC_FIRMWARE_VERSION "0.2.0"
#define PMIC_WATCHDOG_TIMEOUT_MS 10000U
static const struct gpio_dt_spec enable = GPIO_DT_SPEC_GET(PMIC_IO, enable_gpios);
static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(PMIC_IO, button_gpios);
#define INPUT_SPEC(node, prop, idx) GPIO_DT_SPEC_GET_BY_IDX(node, prop, idx),
static const struct gpio_dt_spec unverified[] = {
    DT_FOREACH_PROP_ELEM(PMIC_IO, unverified_gpios, INPUT_SPEC)
};
static const struct i2c_dt_spec temperature =
    I2C_DT_SPEC_GET(DT_NODELABEL(pmic_temperature));
static const struct device *const eeprom = DEVICE_DT_GET(DT_NODELABEL(pmic_eeprom));
static const struct device *const console = DEVICE_DT_GET(DT_NODELABEL(pmic_cdc));
static const struct device *const watchdog = DEVICE_DT_GET(DT_NODELABEL(wdt0));

static uint8_t eeprom_header[PMIC_EEPROM_HEADER_LEN];
static char eeprom_hex[(2U * PMIC_EEPROM_HEADER_LEN) + 1U];
static int eeprom_rc = -ENODEV;
static int gpio_ready_rc = -ENODEV;
static int bms_proto_rc = -ENODEV;
static int reset_cause_rc = -ENODEV;
static uint32_t reset_cause;
static unsigned int temp_fail_streak;
static int watchdog_rc = -ENODEV;
static int watchdog_channel = -1;
static K_MUTEX_DEFINE(output_lock);
K_THREAD_STACK_DEFINE(console_stack, CONSOLE_STACK_SIZE);
static struct k_thread console_thread_data;
static char console_line[CONSOLE_LINE_MAX];
static size_t console_len;
static int console_overflow;

static int configure_pins(void)
{
    int rc;

    if (!gpio_is_ready_dt(&enable) || !gpio_is_ready_dt(&button)) {
        return -ENODEV;
    }
    rc = gpio_pin_configure_dt(&enable, GPIO_OUTPUT_INACTIVE);
    if (rc != 0) {
        return rc;
    }
    for (size_t i = 0; i < ARRAY_SIZE(unverified); ++i) {
        if (!gpio_is_ready_dt(&unverified[i])) {
            return -ENODEV;
        }
        rc = gpio_pin_configure_dt(&unverified[i], GPIO_INPUT);
        if (rc != 0) {
            return rc;
        }
    }
    return gpio_pin_configure_dt(&button, GPIO_INPUT);
}

static int read_temperature(int32_t *microdegrees)
{
    uint8_t config[2];
    uint8_t raw[2];
    int rc;

    if (!i2c_is_ready_dt(&temperature)) {
        return -ENODEV;
    }
    rc = i2c_burst_read_dt(&temperature, 1, config, sizeof(config));
    if (rc != 0) {
        return rc;
    }
    /* A shutdown sensor can retain an old conversion. Never present it as live. */
    if ((config[0] & 0x01U) != 0U) {
        return -EAGAIN;
    }
    rc = i2c_burst_read_dt(&temperature, 0, raw, sizeof(raw));
    if (rc != 0) {
        return rc;
    }
    return tmp112_decode(((uint16_t)raw[0] << 8) | raw[1],
                         (config[1] & 0x10U) != 0U, microdegrees);
}

static int read_eeprom_range(uint16_t offset, uint8_t *data, size_t length)
{
    size_t done = 0U;

    if (!device_is_ready(eeprom)) {
        return -ENODEV;
    }
    /* Split on the 256-byte block select boundary of the 24LC16B. */
    while (done < length) {
        const size_t room = 256U - ((offset + done) & 0xFFU);
        const size_t chunk = MIN(length - done, room);
        const int rc = eeprom_read(eeprom, offset + done, data + done, chunk);

        if (rc < 0) {
            return rc;
        }
        done += chunk;
    }
    return 0;
}

static int read_eeprom_header(uint8_t *header)
{
    /* Read-only: the 24LC16B may hold factory data, never write it here. */
    return read_eeprom_range(0U, header, PMIC_EEPROM_HEADER_LEN);
}

static int bms_protocol_self_test(void)
{
    uint8_t body[SCUD_BMS_0X31_LEN] = {0};
    uint8_t frame[SCUD_BMS_0X31_LEN + 7U];
    struct scud_bms_parser parser;
    struct scud_bms_sample sample;
    size_t length;

    body[0] = 0xC8U;
    body[1] = 0x22U;
    body[2] = 0xFBU;
    body[3] = 0x2EU;
    body[4] = 0x00U;
    body[5] = 0xFDU;
    body[6] = 87U;
    body[7] = 0x01U;
    body[8] = 0x02U;
    body[9] = 0x03U;
    body[10] = 0x04U;

    length = scud_bms_build_frame(0x31U, body, sizeof(body), frame);
    if (!scud_bms_frame_valid(frame, length)) {
        return -EIO;
    }
    scud_bms_parser_reset(&parser);
    for (size_t i = 0U; i < length; ++i) {
        if (scud_bms_parser_feed(&parser, frame[i]) != (i + 1U == length)) {
            return -EIO;
        }
    }
    if (scud_bms_decode_0x31(parser.command, parser.length, parser.body,
                             &sample) != 0) {
        return -EIO;
    }
    if (sample.voltage_mv != 51234U || sample.current_ma != -1234 ||
        sample.temperature_c10 != 253 || sample.soc != 87U ||
        sample.protect_status != 0x01020304U) {
        return -EIO;
    }
    return 0;
}

static int watchdog_start(void)
{
    struct wdt_timeout_cfg config = {
        .window = {.min = 0U, .max = PMIC_WATCHDOG_TIMEOUT_MS},
        .callback = NULL,
        .flags = WDT_FLAG_RESET_SOC,
    };
    int channel;
    int rc;

    if (!device_is_ready(watchdog)) {
        return -ENODEV;
    }
    channel = wdt_install_timeout(watchdog, &config);
    if (channel < 0) {
        return channel;
    }
    rc = wdt_setup(watchdog, 0U);
    return rc < 0 ? rc : channel;
}

static void note_temperature_result(int rc)
{
    if (rc == 0) {
        temp_fail_streak = 0U;
    } else if (temp_fail_streak < 1000U) {
        ++temp_fail_streak;
    }
}

static const char *temperature_state(int rc, int32_t microdegrees)
{
    const float celsius = (float)microdegrees / 1000000.0f;

    if (rc != 0) {
        return "unavailable";
    }
    if (!app_charge_temperature_valid(celsius)) {
        return "invalid";
    }
    return app_charge_temperature_ready(celsius) ? "ok" : "warn";
}

static void print_status_locked(void)
{
    int32_t temp = 0;
    const int temp_rc = read_temperature(&temp);
    const int key = gpio_ready_rc == 0 ? gpio_pin_get_dt(&button) : gpio_ready_rc;
    const float temp_c = (float)temp / 1000000.0f;
    const char *const temp_state = temperature_state(temp_rc, temp);
    const unsigned ready = app_left_charge_ready(
        0.0f, 0.0f, 0.0f, temp_rc == 0 ? temp_c : -273.15f, 0.0f, 0U, 1U);
    const int health_ok = temp_rc == 0 && app_charge_temperature_ready(temp_c) &&
                          eeprom_rc == 0 && watchdog_rc == 0;

    note_temperature_result(temp_rc);

    printk("pmic uptime_ms=%lld mode=read_only gpio_error=%d "
           "button=%d charge_ready=%u charge_enabled=0 "
           "bms=unavailable adc=unavailable bms_proto=%s ",
           (long long)k_uptime_get(), gpio_ready_rc, key, ready,
           bms_proto_rc == 0 ? "ok" : "fail");
    if (watchdog_rc == 0) {
        printk("wdt=ok ");
    } else {
        printk("wdt=error=%d ", watchdog_rc);
    }
    if (reset_cause_rc == 0) {
        printk("reset_cause=0x%08x ", reset_cause);
    } else {
        printk("reset_cause=unavailable ");
    }
    if (eeprom_rc == 0) {
        printk("eeprom=ok eeprom_head=%s ", eeprom_hex);
    } else {
        printk("eeprom=unavailable eeprom_error=%d ", eeprom_rc);
    }
    if (temp_rc == 0) {
        printk("temperature_uc=%d temperature_valid=1 ", temp);
    } else {
        printk("temperature_valid=0 temperature_error=%d ", temp_rc);
    }
    printk("temp_state=%s temp_fail_streak=%u health=%s\n", temp_state,
           temp_fail_streak, health_ok ? "ok" : "degraded");
}

static void print_status(void)
{
    k_mutex_lock(&output_lock, K_FOREVER);
    print_status_locked();
    k_mutex_unlock(&output_lock);
}

static void print_temperature_locked(void)
{
    int32_t temp = 0;
    const int rc = read_temperature(&temp);

    note_temperature_result(rc);
    if (rc == 0) {
        printk("temperature_uc=%d temperature_valid=1 ", temp);
    } else {
        printk("temperature_valid=0 temperature_error=%d ", rc);
    }
    printk("temp_state=%s temp_fail_streak=%u\n",
           temperature_state(rc, temp), temp_fail_streak);
}

static void print_eeprom_locked(uint16_t offset, uint16_t length)
{
    uint8_t data[PMIC_EEPROM_MAX_READ];
    char hex[33];
    int rc;

    if (length > sizeof(data)) {
        length = sizeof(data);
    }
    rc = read_eeprom_range(offset, data, length);
    if (rc < 0) {
        printk("eeprom=unavailable eeprom_error=%d\n", rc);
        return;
    }
    for (uint16_t done = 0U; done < length; done += 16U) {
        const size_t count = MIN((size_t)(length - done), 16U);

        hex_encode(&data[done], count, hex, sizeof(hex));
        printk("eeprom %u: %s\n", offset + done, hex);
    }
}

static void handle_line(const char *line)
{
    struct pmic_request request;

    k_mutex_lock(&output_lock, K_FOREVER);
    if (pmic_parse_command(line, &request) != 0) {
        printk("error: unknown command; type help\n");
    } else {
        switch (request.command) {
        case PMIC_CMD_NONE:
            break;
        case PMIC_CMD_HELP:
            printk("commands: help version status temp button recover "
                   "eeprom <offset> <len>\n");
            break;
        case PMIC_CMD_VERSION:
            printk("firmware=%s version=%s build=%s %s\n", PMIC_FIRMWARE_NAME,
                   PMIC_FIRMWARE_VERSION, __DATE__, __TIME__);
            break;
        case PMIC_CMD_STATUS:
            print_status_locked();
            break;
        case PMIC_CMD_TEMP:
            print_temperature_locked();
            break;
        case PMIC_CMD_BUTTON: {
            const int key =
                gpio_ready_rc == 0 ? gpio_pin_get_dt(&button) : gpio_ready_rc;

            printk("button=%d\n", key);
            break;
        }
        case PMIC_CMD_RECOVER: {
            const int rc = i2c_recover_bus(temperature.bus);

            if (rc == 0) {
                printk("i2c_recover=ok\n");
            } else {
                printk("i2c_recover=error=%d\n", rc);
            }
            break;
        }
        case PMIC_CMD_EEPROM:
            print_eeprom_locked(request.offset, request.length);
            break;
        case PMIC_CMD_INVALID:
        default:
            printk("error: unknown command; type help\n");
            break;
        }
    }
    k_mutex_unlock(&output_lock);
}

static void console_thread(void *arg1, void *arg2, void *arg3)
{
    ARG_UNUSED(arg1);
    ARG_UNUSED(arg2);
    ARG_UNUSED(arg3);

    for (;;) {
        unsigned char ch;

        if (uart_poll_in(console, &ch) != 0) {
            k_sleep(K_MSEC(10));
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (!console_overflow && console_len > 0U) {
                console_line[console_len] = '\0';
                handle_line(console_line);
            }
            console_len = 0U;
            console_overflow = 0;
        } else if (ch == 0x7f || ch == '\b') {
            if (console_len > 0U) {
                --console_len;
            }
        } else if (ch >= 0x20U && ch < 0x7fU) {
            if (console_len + 1U < sizeof(console_line)) {
                console_line[console_len++] = (char)ch;
            } else {
                console_overflow = 1;
            }
        }
    }
}

int main(void)
{
    gpio_ready_rc = configure_pins();

    /* Wait for at least the slowest TMP112 continuous conversion after boot. */
    k_sleep(K_SECONDS(4));

    bms_proto_rc = bms_protocol_self_test();
    reset_cause_rc = hwinfo_get_reset_cause(&reset_cause);
    watchdog_channel = watchdog_start();
    watchdog_rc = watchdog_channel < 0 ? watchdog_channel : 0;

    /* Dump the first bytes once so an absent or blank EEPROM is visible. */
    eeprom_rc = read_eeprom_header(eeprom_header);
    if (eeprom_rc == 0) {
        hex_encode(eeprom_header, PMIC_EEPROM_HEADER_LEN, eeprom_hex,
                   sizeof(eeprom_hex));
    }

    if (device_is_ready(console)) {
        k_thread_create(&console_thread_data, console_stack,
                        K_THREAD_STACK_SIZEOF(console_stack), console_thread,
                        NULL, NULL, NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
    }

    for (;;) {
        if (watchdog_channel >= 0) {
            (void)wdt_feed(watchdog, watchdog_channel);
        }
        print_status();
        k_sleep(K_SECONDS(1));
    }
    return 0;
}
