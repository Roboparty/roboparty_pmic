#include "board_esp32s3.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <driver/gpio.h>
#include <esp_rom_sys.h>
#include <esp_timer.h>
#include <driver/i2c_master.h>
#include <driver/ledc.h>
#include <driver/uart.h>
#include <esp_adc/adc_cali.h>
#include <esp_adc/adc_cali_scheme.h>
#include <esp_adc/adc_oneshot.h>

static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_adc_cali;
static i2c_master_bus_handle_t s_i2c_bus;
static SemaphoreHandle_t s_i2c_lock;

static void board_pin_output(int pin)
{
    if (pin < 0) {
        return;
    }

    gpio_config_t config = {
        .pin_bit_mask = 1ULL << pin,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&config);
}

static void board_pin_input_pullup(int pin)
{
    if (pin < 0) {
        return;
    }

    gpio_config_t config = {
        .pin_bit_mask = 1ULL << pin,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    (void)gpio_config(&config);
}

static uart_port_t board_uart_num(board_uart_port_t port)
{
    switch (port) {
    case BOARD_UART_DEBUG:
        return UART_NUM_0;
    case BOARD_UART_BMS:
        return UART_NUM_1;
    case BOARD_UART_HOST:
        return UART_NUM_2;
    default:
        return UART_NUM_MAX;
    }
}

static void board_uart_pins(board_uart_port_t port, int *tx, int *rx)
{
    switch (port) {
    case BOARD_UART_DEBUG:
        *tx = BOARD_PIN_DEBUG_UART_TX;
        *rx = BOARD_PIN_DEBUG_UART_RX;
        break;
    case BOARD_UART_BMS:
        *tx = BOARD_PIN_BMS_UART_TX;
        *rx = BOARD_PIN_BMS_UART_RX;
        break;
    case BOARD_UART_HOST:
        *tx = BOARD_PIN_HOST_UART_TX;
        *rx = BOARD_PIN_HOST_UART_RX;
        break;
    default:
        *tx = -1;
        *rx = -1;
        break;
    }
}

int board_adc_init(void)
{
    adc_oneshot_unit_init_cfg_t unit_config = {
        .unit_id = ADC_UNIT_1,
    };
    adc_oneshot_chan_cfg_t channel_config = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    adc_cali_curve_fitting_config_t cali_config = {
        .unit_id = ADC_UNIT_1,
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };

    if (adc_oneshot_new_unit(&unit_config, &s_adc) != ESP_OK) {
        return -1;
    }

    if (adc_oneshot_config_channel(s_adc, ADC_CHANNEL_4, &channel_config) != ESP_OK ||
        adc_oneshot_config_channel(s_adc, ADC_CHANNEL_5, &channel_config) != ESP_OK) {
        return -1;
    }

    if (adc_cali_create_scheme_curve_fitting(&cali_config, &s_adc_cali) != ESP_OK) {
        s_adc_cali = NULL;
    }

    return 0;
}

int board_adc_read_mv(int pin)
{
    adc_channel_t channel;
    int raw = 0;
    int voltage = 0;

    if (s_adc == NULL) {
        return -1;
    }

    if (pin == BOARD_PIN_ADC_5V) {
        channel = ADC_CHANNEL_4;
    } else if (pin == BOARD_PIN_ADC_48V) {
        channel = ADC_CHANNEL_5;
    } else {
        return -1;
    }

    if (adc_oneshot_read(s_adc, channel, &raw) != ESP_OK) {
        return -1;
    }

    if (s_adc_cali != NULL && adc_cali_raw_to_voltage(s_adc_cali, raw, &voltage) == ESP_OK) {
        return voltage;
    }

    return raw * 3300 / 4095;
}

int board_uart_init(board_uart_port_t port)
{
    int tx;
    int rx;
    uart_port_t uart = board_uart_num(port);
    uart_config_t config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    board_uart_pins(port, &tx, &rx);
    if (uart == UART_NUM_MAX || tx < 0 || rx < 0) {
        return -1;
    }

    if (uart_param_config(uart, &config) != ESP_OK) {
        return -1;
    }
    if (uart_set_pin(uart, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        return -1;
    }
    if (uart_driver_install(uart, 1024, 1024, 0, NULL, 0) != ESP_OK) {
        return -1;
    }

    return 0;
}

int board_uart_set_baud(board_uart_port_t port, uint32_t baud)
{
    uart_port_t uart = board_uart_num(port);
    uart_config_t config = {
        .baud_rate = (int)baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    if (uart == UART_NUM_MAX) {
        return -1;
    }

    return uart_param_config(uart, &config) == ESP_OK ? 0 : -1;
}

int board_uart_write(board_uart_port_t port, const uint8_t *data, size_t length)
{
    uart_port_t uart = board_uart_num(port);

    if (uart == UART_NUM_MAX || data == NULL) {
        return -1;
    }

    return uart_write_bytes(uart, data, length);
}

int board_uart_read(board_uart_port_t port, uint8_t *data, size_t length, int timeout_ms)
{
    uart_port_t uart = board_uart_num(port);
    size_t received = 0;
    int64_t start;

    if (uart == UART_NUM_MAX || data == NULL || length == 0) {
        return -1;
    }

    start = esp_timer_get_time();
    while (received < length) {
        int count = uart_read_bytes(uart, data + received, length - received, 1);
        if (count > 0) {
            received += (size_t)count;
        }
        if (timeout_ms <= 0 || (esp_timer_get_time() - start) / 1000 >= timeout_ms) {
            break;
        }
    }

    return (int)received;
}

void board_uart_flush(board_uart_port_t port)
{
    uart_port_t uart = board_uart_num(port);

    if (uart != UART_NUM_MAX) {
        (void)uart_flush_input(uart);
    }
}

static int board_i2c_bus_new(void)
{
    i2c_master_bus_config_t config = {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = I2C_NUM_0,
        .scl_io_num = BOARD_PIN_I2C_SCL,
        .sda_io_num = BOARD_PIN_I2C_SDA,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    return i2c_new_master_bus(&config, &s_i2c_bus) == ESP_OK ? 0 : -1;
}

static int board_i2c_recover_locked(void)
{
    if (s_i2c_bus != NULL) {
        (void)i2c_del_master_bus(s_i2c_bus);
        s_i2c_bus = NULL;
    }

    (void)gpio_set_direction(BOARD_PIN_I2C_SCL, GPIO_MODE_OUTPUT_OD);
    (void)gpio_set_direction(BOARD_PIN_I2C_SDA, GPIO_MODE_OUTPUT_OD);
    (void)gpio_set_level(BOARD_PIN_I2C_SDA, 1);
    (void)gpio_set_level(BOARD_PIN_I2C_SCL, 1);
    esp_rom_delay_us(10);

    for (uint8_t i = 0; i < 9u; i++) {
        (void)gpio_set_level(BOARD_PIN_I2C_SCL, 0);
        esp_rom_delay_us(5);
        (void)gpio_set_level(BOARD_PIN_I2C_SCL, 1);
        esp_rom_delay_us(5);
    }

    (void)gpio_set_level(BOARD_PIN_I2C_SDA, 0);
    esp_rom_delay_us(5);
    (void)gpio_set_level(BOARD_PIN_I2C_SCL, 1);
    esp_rom_delay_us(5);
    (void)gpio_set_level(BOARD_PIN_I2C_SCL, 0);
    esp_rom_delay_us(5);
    (void)gpio_set_level(BOARD_PIN_I2C_SDA, 1);
    esp_rom_delay_us(5);
    (void)gpio_set_level(BOARD_PIN_I2C_SCL, 1);
    esp_rom_delay_us(5);

    return board_i2c_bus_new();
}

int board_i2c_init(void)
{
    if (s_i2c_lock == NULL) {
        s_i2c_lock = xSemaphoreCreateMutex();
        if (s_i2c_lock == NULL) {
            return -1;
        }
    }

    return board_i2c_bus_new();
}

static int board_i2c_add_device(uint8_t address, i2c_master_dev_handle_t *device)
{
    i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = 400000,
    };

    if (s_i2c_bus == NULL) {
        return -1;
    }

    return i2c_master_bus_add_device(s_i2c_bus, &config, device) == ESP_OK ? 0 : -1;
}

int board_i2c_write(uint8_t address, uint8_t reg, const uint8_t *data, size_t length)
{
    uint8_t buffer[32];
    i2c_master_dev_handle_t device;
    esp_err_t error;
    int result;

    if (data == NULL || length + 1 > sizeof(buffer) || s_i2c_lock == NULL) {
        return -1;
    }

    (void)xSemaphoreTake(s_i2c_lock, portMAX_DELAY);
    if (board_i2c_add_device(address, &device) != 0) {
        (void)xSemaphoreGive(s_i2c_lock);
        return -1;
    }

    buffer[0] = reg;
    for (size_t i = 0; i < length; i++) {
        buffer[i + 1] = data[i];
    }

    error = i2c_master_transmit(device, buffer, length + 1, 50);
    result = error == ESP_OK ? 0 : -1;
    (void)i2c_master_bus_rm_device(device);
    if (error == ESP_ERR_TIMEOUT && board_i2c_recover_locked() == 0 &&
        board_i2c_add_device(address, &device) == 0) {
        result = i2c_master_transmit(device, buffer, length + 1, 50) == ESP_OK ? 0 : -1;
        (void)i2c_master_bus_rm_device(device);
    }
    (void)xSemaphoreGive(s_i2c_lock);
    return result;
}

int board_i2c_read(uint8_t address, uint8_t reg, uint8_t *data, size_t length)
{
    i2c_master_dev_handle_t device;
    esp_err_t error;
    int result;

    if (data == NULL || length == 0 || s_i2c_lock == NULL) {
        return -1;
    }

    (void)xSemaphoreTake(s_i2c_lock, portMAX_DELAY);
    if (board_i2c_add_device(address, &device) != 0) {
        (void)xSemaphoreGive(s_i2c_lock);
        return -1;
    }

    error = i2c_master_transmit_receive(device, &reg, 1, data, length, 50);
    result = error == ESP_OK ? 0 : -1;
    (void)i2c_master_bus_rm_device(device);
    if (error == ESP_ERR_TIMEOUT && board_i2c_recover_locked() == 0 &&
        board_i2c_add_device(address, &device) == 0) {
        result = i2c_master_transmit_receive(device, &reg, 1, data, length, 50) == ESP_OK ? 0 : -1;
        (void)i2c_master_bus_rm_device(device);
    }
    (void)xSemaphoreGive(s_i2c_lock);
    return result;
}

int board_pwm_init(void)
{
    ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const int pins[] = {
        BOARD_PIN_LED_R,
        BOARD_PIN_LED_G,
        BOARD_PIN_LED_B,
    };
    const ledc_channel_t channels[] = {
        LEDC_CHANNEL_0,
        LEDC_CHANNEL_1,
        LEDC_CHANNEL_2,
    };

    if (ledc_timer_config(&timer) != ESP_OK) {
        return -1;
    }

    for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++) {
        ledc_channel_config_t channel = {
            .gpio_num = pins[i],
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = channels[i],
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = LEDC_TIMER_0,
            .duty = 1023,
            .hpoint = 0,
        };
        if (ledc_channel_config(&channel) != ESP_OK) {
            return -1;
        }
    }

    board_rgb_set(0, 0, 0);
    return 0;
}

int board_pwm_set(board_pwm_channel_t channel, uint32_t duty)
{
    if (channel > BOARD_PWM_LED_B) {
        return -1;
    }

    if (ledc_set_duty(LEDC_LOW_SPEED_MODE, (ledc_channel_t)channel, duty) != ESP_OK) {
        return -1;
    }

    return ledc_update_duty(LEDC_LOW_SPEED_MODE, (ledc_channel_t)channel) == ESP_OK ? 0 : -1;
}

void board_rgb_set(uint8_t red, uint8_t green, uint8_t blue)
{
    uint32_t r = 1023u - ((uint32_t)red * 1023u) / 255u;
    uint32_t g = 1023u - ((uint32_t)green * 1023u) / 255u;
    uint32_t b = 1023u - ((uint32_t)blue * 1023u) / 255u;

    (void)board_pwm_set(BOARD_PWM_LED_R, r);
    (void)board_pwm_set(BOARD_PWM_LED_G, g);
    (void)board_pwm_set(BOARD_PWM_LED_B, b);
}

void board_init(void)
{
    board_pin_output(BOARD_PIN_MOS_48V_EN);
    board_gpio_write(BOARD_PIN_MOS_48V_EN, 0);

    board_pin_output(BOARD_PIN_WS2812_DATA);
    board_gpio_write(BOARD_PIN_WS2812_DATA, 0);

    board_pin_input_pullup(BOARD_PIN_BUTTON_1);
    board_pin_input_pullup(BOARD_PIN_BUTTON_2);

    (void)board_adc_init();
    (void)board_i2c_init();
    (void)board_pwm_init();
    (void)board_uart_init(BOARD_UART_BMS);
    (void)board_uart_init(BOARD_UART_HOST);
}

int board_gpio_write(int pin, int level)
{
    if (pin < 0) {
        return -1;
    }
    return (int)gpio_set_level((gpio_num_t)pin, level);
}

int board_gpio_read(int pin)
{
    if (pin < 0) {
        return -1;
    }
    return gpio_get_level((gpio_num_t)pin);
}
