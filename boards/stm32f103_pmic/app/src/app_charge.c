#include <rtthread.h>
#include <math.h>

#include "app_board.h"
#include "app_charge.h"
#include "app_charge_policy.h"
#include "app_config.h"
#include "app_state.h"

#include "ch224.h"
#include "bsp.h"
#include "pinout.h"
#ifdef PMIC_GD32_LAYOUT
#include "led_strip.h"
#endif
#include "tmp100.h"

static struct rt_semaphore adc_done;

void app_charge_init(void)
{
    rt_sem_init(&adc_done, "adc", 0, RT_IPC_FLAG_PRIO);

    bsp_pwm_init();
    bsp_adc_init();
#ifdef PMIC_GD32_LAYOUT
    bsp_ntc_init();
    led_strip_init();
    led_strip_set_all(30U, 30U, 30U); /* dim white, same as RoboPi2 boot */
    led_strip_show();
#endif
    ApplyConfig();

#ifdef PMIC_GD32_LAYOUT
    if (!app_charge_hw_config_valid())
    {
        /* A bad divider ratio would make every threshold meaningless. */
        app_state_lock();
        pEnvSecure->exception = 1;
        app_state_unlock();
        app_config_exception_shutdown();
    }
#endif
}

static int adc_sample(void)
{
    if (bsp_adc_start() != 0)
    {
        return -1;
    }

    if (rt_sem_take(&adc_done, rt_tick_from_millisecond(100)) != RT_EOK)
    {
        bsp_adc_stop();
        while (rt_sem_trytake(&adc_done) == RT_EOK)
        {
        }
        return -1;
    }

    return 0;
}

void bsp_adc_complete(void)
{
    rt_sem_release(&adc_done);
}

static void charge_safety_check(void)
{
    float chrg_v;
    float bat_v;
    float chrg_i;
    float est_temp;
#ifdef PMIC_BOARD_HAS_BMS
    uint16_t soc;
    uint8_t bat_inst;
    uint8_t ir_rec;
#endif
    uint8_t trip;

    app_state_lock();
    chrg_v = pEnvSecure->estimate_chrg_volt;
    bat_v = pEnvSecure->estimate_bat_volt;
    chrg_i = pEnvSecure->estimate_chrg_current;
    est_temp = pEnvSecure->estimate_temp;
#ifdef PMIC_BOARD_HAS_BMS
    soc = BmsSoc[0];
    bat_inst = BAT_INST;
    ir_rec = IR_REC;
#endif
    trip = (chrg_v >= 32.0f) ||
#ifdef PMIC_BOARD_HAS_BMS
           (chrg_v >= 5.5f && chrg_v <= 16.0f) ||
#endif
           (bat_v >= 55.0f) ||
           !app_charge_temperature_ready(est_temp) ||
           (chrg_i >= 6.0f)
#ifdef PMIC_BOARD_HAS_BMS
           || (chrg_v >= 16.0f && soc == 100)
           || (bat_inst == 0 && ir_rec == 1)
#endif
           ;
    if (trip)
    {
        pEnvSecure->exception = 1;
    }
    app_state_unlock();

    if (trip)
    {
        app_config_exception_shutdown();
    }
}

#ifdef PMIC_GD32_LAYOUT
/* GD32 hardware guard: ADC_CHG senses the 48 V charger input (V_CHG,
 * 42-54.6 V) and ADC_30V the 8S standby pack (27-33.6 V).  The shared
 * charge_safety_check() thresholds belong to the left board, so keep a
 * separate guard here until charging itself is implemented. */
static void gd32_safety_check(float chrg_v, float bat_v, float temperature)
{
    uint8_t trip = (chrg_v >= 58.0f) ||
                   (bat_v >= 35.0f) ||
                   !app_charge_temperature_ready(temperature);

    if (trip)
    {
        app_state_lock();
        pEnvSecure->exception = 1;
        app_state_unlock();
        app_config_exception_shutdown();
    }
}

static float gd32_ntc_temperature(uint16_t raw)
{
    /* GD32 "FAN_CONTROL" sheet (POWER p.10): external NTC on CN8 with a
     * 22k pull-up to 3V3 (R57) and an LM321 unity buffer (U34) into
     * NTC_ADC (PB11 / ADC1_IN17).
     *   V_adc = 3.3 * R_ntc / (22k + R_ntc)
     * Caveat: LM321 is not rail-to-rail (input/output saturate around
     * V+ - 1.5 V = 1.8 V), so readings below roughly 0 C are not usable. */
    const float vref = 3.3f;
    const float r_pullup = 22000.0f; /* R57 */
    const float r25 = 10000.0f;
    const float beta = 3435.0f;
    const float t0 = 298.15f;

    float vadc = (float)raw / 4095.0f * vref;
    float r_ntc;
    float inv_t;

    if (vadc <= 0.0f || vadc >= vref)
        return -273.15f;

    r_ntc = r_pullup * vadc / (vref - vadc);
    if (r_ntc <= 0.0f)
        return -273.15f;

    inv_t = 1.0f / t0 + (1.0f / beta) * logf(r_ntc / r25);
    if (inv_t <= 0.0f)
        return -273.15f;

    return 1.0f / inv_t - 273.15f;
}

static void app_charge_gd32_loop(void *parameter)
{
    /* Divider gains: see APP_ADC_GD32_RATIO_* in app_charge_policy.h. */
    static uint8_t last_led_state = 0xFFU;

    (void)parameter;
    rt_thread_mdelay(1000);

    for (;;)
    {
        uint8_t en12;
        uint8_t en24;

        app_state_lock();
        en12 = PWR_12V_EN;
        en24 = PWR_24V_EN;
        app_state_unlock();

        if (adc_sample() == 0)
        {
            float v48 = app_adc_to_value(bsp_adc_values[BSP_ADC_48V], APP_ADC_GD32_RATIO_48V);
            float v5 = app_adc_to_value(bsp_adc_values[BSP_ADC_5V0], APP_ADC_GD32_RATIO_5V0);
            float v33 = app_adc_to_value(bsp_adc_values[BSP_ADC_3V3], APP_ADC_GD32_RATIO_3V3);
            float vchg = app_adc_to_value(bsp_adc_values[BSP_ADC_CHG], APP_ADC_GD32_RATIO_CHG);
            float v30 = app_adc_to_value(bsp_adc_values[BSP_ADC_30V], APP_ADC_GD32_RATIO_30V);
            float v12 = app_adc_to_value(bsp_adc_values[BSP_ADC_12V], APP_ADC_GD32_RATIO_12V);
            uint16_t ntc_raw;
            float ntc_temp = -273.15f;

            if (bsp_ntc_read(&ntc_raw) == 0)
                ntc_temp = gd32_ntc_temperature(ntc_raw);

            uint8_t fault;
            uint8_t led_state;

            app_state_lock();
            CHRG_V = vchg;
            BAT_V = v30;
            CHRG_I = 0.0f;
            CHRG_PWR = 0U;
            temp = ntc_temp;
            MAIN_V = v48;
            RAIL_12V = v12;
            RAIL_5V = v5;
            RAIL_3V3 = v33;
            BAT_INST = (bsp_pin_read(BOARD_PIN_ID_SBAT) == 0 ||
                        bsp_pin_read(BOARD_PIN_ID_MBAT) == 0) ? 1U : 0U;

            /* Feed the shared estimates for status/telemetry. */
            pEnvSecure->estimate_bat_volt = v30;
            pEnvSecure->estimate_chrg_volt = vchg;
            pEnvSecure->estimate_chrg_current = 0.0f;
            pEnvSecure->estimate_temp = ntc_temp;
            app_state_unlock();

            gd32_safety_check(vchg, v30, ntc_temp);

            app_state_lock();
            fault = pEnvSecure->exception;
            app_state_unlock();

            /* Placeholder status: green in 27..33.6 V, orange out of range,
             * red on a latched fault. All 12 LEDs share one colour. */
            if (fault)
                led_state = 1U;
            else if (v30 < 27.0f || v30 > 33.6f)
                led_state = 2U;
            else
                led_state = 0U;

            if (led_state != last_led_state)
            {
                if (led_state == 1U)
                    led_strip_set_all(8U, 0U, 0U);
                else if (led_state == 2U)
                    led_strip_set_all(8U, 4U, 0U);
                else
                    led_strip_set_all(0U, 8U, 0U);
                led_strip_show();
                last_led_state = led_state;
            }
        }

        bsp_pin_write(BOARD_PIN_12V_EN, en12);
        bsp_pin_write(BOARD_PIN_24V_EN, en24);
        /* Charging and the 30 V battery switch stay off until SHP8808 lands.
         * NOTE (schematic review): on GD32 V0.1 the 12V_EN/24V_EN labels sit
         * on the VCC_12V/VCC_24V node at U10/U11, so these pins must not be
         * driven until that net is confirmed. */
        bsp_pin_write(BOARD_PIN_BAT_SW, 0);

        app_state_lock();
        PWR_12V_PG = (uint8_t)bsp_pin_read(BOARD_PIN_12V_PG);
        PWR_24V_PG = (uint8_t)bsp_pin_read(BOARD_PIN_24V_PG);
        app_state_unlock();

        app_config_set_charge(0U, 0U);
        /* Fan stays under host/config control; do not force it off here. */

        rt_thread_mdelay(300);
    }
}
#endif

void app_charge_thread_entry(void *parameter)
{
#ifdef PMIC_GD32_LAYOUT
    app_charge_gd32_loop(parameter);
#else
    uint8_t sample_count = 0;
#ifdef PMIC_BOARD_LEGACY_LEFT
    uint8_t valid_samples = 0;
    uint8_t adc_valid = 0;
    float pa1_v = 0.0f;
#endif
    float sum_bat_v = 0.0f;
    float sum_chrg_i = 0.0f;
    float sum_chrg_v = 0.0f;
    float sum_temp = 0.0f;
    uint32_t ch224_i2c_errors = 0;

    (void)parameter;

    rt_thread_mdelay(1000);

    while (1)
    {
        if (adc_sample() == 0)
        {
#ifdef PMIC_BOARD_LEGACY_LEFT
            adc_valid = 1;
            pa1_v = app_adc_to_value(bsp_adc_values[1], 1.0f);
            if (valid_samples < 3U)
            {
                valid_samples++;
            }
#endif
            float chrg_i = app_adc_to_value(bsp_adc_values[0], APP_ADC_RATIO_CHRG_I);
            float bat_v = app_adc_to_value(bsp_adc_values[1], APP_ADC_RATIO_BAT_V);
            float chrg_v = app_adc_to_value(bsp_adc_values[2], APP_ADC_RATIO_CHRG_V);
            float temperature = TMP100_GetTemperature();
            if (!app_charge_temperature_valid(temperature))
            {
                /* Latch before averaging: one failed sample must inhibit charging. */
                app_state_lock();
                pEnvSecure->exception = 1;
                app_state_unlock();
                app_config_exception_shutdown();
            }

            app_state_lock();
            CHRG_I = chrg_i;
            BAT_V = bat_v;
            CHRG_V = chrg_v;
            CHRG_PWR = (uint16_t)(chrg_i * chrg_v + 0.5f);
            temp = temperature;
            app_state_unlock();

            sum_bat_v += bat_v;
            sum_chrg_i += chrg_i;
            sum_chrg_v += chrg_v;
            sum_temp += temperature;
            sample_count++;

            if (sample_count >= 3)
            {
                app_state_lock();
                pEnvSecure->estimate_pre_chrg_volt = pEnvSecure->estimate_chrg_volt;
                pEnvSecure->estimate_bat_volt = sum_bat_v / 3.0f;
                pEnvSecure->estimate_chrg_current = sum_chrg_i / 3.0f;
                pEnvSecure->estimate_chrg_volt = sum_chrg_v / 3.0f;
                pEnvSecure->estimate_temp = sum_temp / 3.0f;
                app_state_unlock();

                sum_bat_v = 0.0f;
                sum_chrg_i = 0.0f;
                sum_chrg_v = 0.0f;
                sum_temp = 0.0f;
                sample_count = 0;

                if (CH224_ReRequestPPS() != 0)
                {
                    ch224_i2c_errors++;
                }
            }
        }
#ifdef PMIC_BOARD_LEGACY_LEFT
        else
        {
            adc_valid = 0;
            valid_samples = 0;
            sample_count = 0;
            sum_bat_v = sum_chrg_i = sum_chrg_v = sum_temp = 0.0f;
        }

        charge_safety_check();
#endif

        uint8_t ch224_current = 0;
        float max_current;
        if (CH224_ReadCurrentValue(&ch224_current) == 0)
        {
            max_current = (float)ch224_current * 0.05f;
        }
        else
        {
            /* An I2C fault must inhibit charging, not look like 0 A. */
            max_current = 0.0f;
            ch224_i2c_errors++;
        }

        float est_temp;
        float chrg_v;
#ifdef PMIC_BOARD_LEGACY_LEFT
        float bat_v;
#endif
        uint8_t exception;
        uint8_t charge_ready;

        app_state_lock();
        CH224_I2C_ERR = ch224_i2c_errors;
        est_temp = pEnvSecure->estimate_temp;
        chrg_v = CHRG_V;
#ifdef PMIC_BOARD_LEGACY_LEFT
        bat_v = BAT_V;
#endif
        exception = pEnvSecure->exception;
#ifdef PMIC_BOARD_LEGACY_LEFT
        charge_ready = app_left_charge_ready(chrg_v,
                                             pEnvSecure->estimate_bat_volt,
                                             pEnvSecure->estimate_chrg_current,
                                             est_temp, max_current,
                                             valid_samples, exception);
#else
        charge_ready = BAT_INST && app_charge_temperature_ready(est_temp);
#endif
        app_state_unlock();

#if defined(GD32F503) && !defined(PMIC_GD32_HARDWARE_VERIFIED)
        charge_ready = 0U;
#endif

        uint8_t fan;
        if (chrg_v >= 16.0f && charge_ready && exception == 0)
        {
            if (est_temp <= 50.0f)
            {
                fan = 49;
            }
            else if (est_temp <= 70.0f)
            {
                fan = (uint8_t)(49.0f + (est_temp - 50.0f) * 2.5f);
            }
            else
            {
                fan = 99;
            }
        }
        else
        {
            fan = 0;
        }
        app_config_set_fan(fan);

        uint8_t charge_enable = 0;
        uint8_t ictrl = 0;
        if (chrg_v >= 16.0f && charge_ready && exception == 0)
        {
#ifdef PMIC_BOARD_LEGACY_LEFT
            if (max_current > 5.0f)
            {
                max_current = 5.0f;
            }
#endif
            ictrl = (uint8_t)(max_current / 5.0f * 70.0f);
            charge_enable = 1;
        }
        app_config_set_charge(charge_enable, ictrl);

#ifdef PMIC_BOARD_LEGACY_LEFT
        uint8_t charge_led = app_left_charge_led(bat_v, charge_enable);
        uint8_t battery_led = app_left_battery_led(pa1_v, adc_valid);
        app_config_set_status_leds(charge_led == 1U, charge_led == 2U);
        bsp_pin_write(BOARD_PIN_BAT_G, battery_led == 1U);
        bsp_pin_write(BOARD_PIN_BAT_R, battery_led == 2U);
#else
        bsp_pin_write(BOARD_PIN_IR_EM, 1);
        rt_thread_mdelay(10);
        uint8_t ir_rec = bsp_pin_read(BOARD_PIN_IR_REC) ^ 0x01;
        bsp_pin_write(BOARD_PIN_IR_EM, 0);

        app_state_lock();
        IR_REC = ir_rec;
        app_state_unlock();
#endif

#ifndef PMIC_BOARD_LEGACY_LEFT
        charge_safety_check();
#endif

        rt_thread_mdelay(300);
    }
#endif
}
