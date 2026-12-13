#include "board.h"
#include "bsp.h"
#include "gd32f50x_gpio.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_timer.h"

/* GD32:
 *   FAN: PB14 -> Q7 (AO3400) low-side switch. PB14 = TIMER0_CH1_ON (AF2).
 *   25 kHz PWM; the complementary output is inverted, so the duty is inverted
 *   in bsp_pwm_set().
 *   Charger current is set by SHP8808 over I2C; there is no charge PWM.
 *   The shared app still drives BSP_PWM_LED_R/G; map them to unused pins.
 */
#define FAN_PWM_PERIOD   10079U   /* 252 MHz / (10079 + 1) = 25 kHz */

void bsp_pwm_init(void)
{
    timer_parameter_struct tp;
    timer_oc_parameter_struct oc;

    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_TIMER0);

    gpio_af_set(GPIOB, GPIO_AF_2, GPIO_PIN_14);
    gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO_PIN_14);
    gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL2, GPIO_PIN_14);

    timer_deinit(TIMER0);
    timer_struct_para_init(&tp);
    tp.prescaler = 0U;
    tp.alignedmode = TIMER_COUNTER_EDGE;
    tp.counterdirection = TIMER_COUNTER_UP;
    tp.period = FAN_PWM_PERIOD;
    tp.clockdivision = TIMER_CKDIV_DIV1;
    tp.repetitioncounter = 0U;
    timer_init(TIMER0, &tp);

    timer_channel_output_struct_para_init(&oc);
    oc.outputstate = TIMER_CCX_DISABLE;   /* main output unused */
    oc.outputnstate = TIMER_CCXN_ENABLE;  /* complementary output on PB14 */
    oc.ocpolarity = TIMER_OC_POLARITY_HIGH;
    oc.ocnpolarity = TIMER_OCN_POLARITY_HIGH;
    oc.ocidlestate = TIMER_OC_IDLE_STATE_LOW;
    oc.ocnidlestate = TIMER_OCN_IDLE_STATE_LOW;
    timer_channel_output_config(TIMER0, TIMER_CH_1, &oc);
    timer_channel_output_pulse_value_config(TIMER0, TIMER_CH_1, FAN_PWM_PERIOD + 1U);
    timer_channel_output_mode_config(TIMER0, TIMER_CH_1, TIMER_OC_MODE_PWM0);
    timer_channel_output_shadow_config(TIMER0, TIMER_CH_1, TIMER_OC_SHADOW_DISABLE);

    timer_primary_output_config(TIMER0, ENABLE);
    timer_auto_reload_shadow_enable(TIMER0);
    timer_enable(TIMER0);

    /* Unused discrete LEDs. */
    bsp_pin_mode(BOARD_PIN_LED_R, BSP_PIN_OUTPUT);
    bsp_pin_mode(BOARD_PIN_LED_G, BSP_PIN_OUTPUT);
    bsp_pin_write(BOARD_PIN_LED_R, 0);
    bsp_pin_write(BOARD_PIN_LED_G, 0);
}

void bsp_pwm_set(int channel, uint16_t value)
{
    uint32_t ccr;

    switch (channel)
    {
    case BSP_PWM_FAN:
        if (value > 99U)
        {
            value = 99U;
        }
        /* Complementary output is inverted: CCR = period - duty. */
        ccr = (FAN_PWM_PERIOD + 1U) -
              ((uint32_t)value * (FAN_PWM_PERIOD + 1U)) / 100U;
        timer_channel_output_pulse_value_config(TIMER0, TIMER_CH_1, ccr);
        break;
    case BSP_PWM_CHARGE:
        /* SHP8808 constant current is configured over I2C (TODO). */
        break;
    case BSP_PWM_LED_R:
        bsp_pin_write(BOARD_PIN_LED_R, value != 0U);
        break;
    case BSP_PWM_LED_G:
        bsp_pin_write(BOARD_PIN_LED_G, value != 0U);
        break;
    default:
        break;
    }
}
