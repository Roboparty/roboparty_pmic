#include "led_strip.h"

#include "gd32f50x.h"
#include "gd32f50x_dma.h"
#include "gd32f50x_gpio.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_timer.h"

/* WS2812B-MINI-V3/W timing at 800 kHz on TIMER15_CH0 (PE5, AF3).
 * T0H 330 ns, T1H 650 ns, period 1.25 us, reset 300 us. */
#define LED_STRIP_LED_COUNT 12U
#define WS2812_BITS         (LED_STRIP_LED_COUNT * 24U)
#define WS2812_RESET_SLOTS  240U /* 240 * 1.25 us = 300 us low */

static uint16_t ws2812_buf[WS2812_BITS + WS2812_RESET_SLOTS];
static uint8_t ws2812_grb[LED_STRIP_LED_COUNT * 3U];
static uint8_t ws2812_ready;

static void ws2812_hw_init(void)
{
    timer_parameter_struct tp;
    timer_oc_parameter_struct oc;

    rcu_periph_clock_enable(RCU_GPIOE);
    rcu_periph_clock_enable(RCU_TIMER15);
    rcu_periph_clock_enable(RCU_DMA0);
    rcu_periph_clock_enable(RCU_DMAMUX);

    gpio_af_set(GPIOE, GPIO_AF_3, GPIO_PIN_5);
    gpio_mode_set(GPIOE, GPIO_MODE_AF, GPIO_PUPD_NONE, GPIO_PIN_5);
    gpio_output_options_set(GPIOE, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL3, GPIO_PIN_5);

    timer_deinit(TIMER15);
    timer_struct_para_init(&tp);
    tp.prescaler = 0;
    tp.alignedmode = TIMER_COUNTER_EDGE;
    tp.counterdirection = TIMER_COUNTER_UP;
    tp.period = (uint32_t)(SystemCoreClock / 800000U) - 1U;
    tp.clockdivision = TIMER_CKDIV_DIV1;
    tp.repetitioncounter = 0;
    timer_init(TIMER15, &tp);

    timer_channel_output_struct_para_init(&oc);
    oc.outputstate = TIMER_CCX_ENABLE;
    oc.outputnstate = TIMER_CCXN_DISABLE;
    oc.ocpolarity = TIMER_OC_POLARITY_HIGH;
    oc.ocnpolarity = TIMER_OCN_POLARITY_HIGH;
    oc.ocidlestate = TIMER_OC_IDLE_STATE_LOW;
    oc.ocnidlestate = TIMER_OCN_IDLE_STATE_LOW;
    timer_channel_output_config(TIMER15, TIMER_CH_0, &oc);
    timer_channel_output_pulse_value_config(TIMER15, TIMER_CH_0, 0U);
    timer_channel_output_mode_config(TIMER15, TIMER_CH_0, TIMER_OC_MODE_PWM0);
    timer_channel_output_shadow_config(TIMER15, TIMER_CH_0, TIMER_OC_SHADOW_DISABLE);

    timer_dma_transfer_config(TIMER15, TIMER_DMACFG_DMATA_CH0CV, TIMER_DMACFG_DMATC_1TRANSFER);
    timer_auto_reload_shadow_enable(TIMER15);
    timer_dma_disable(TIMER15, TIMER_DMA_UPD);
    timer_disable(TIMER15);
}

static void ws2812_dma_start(const uint16_t *src, uint32_t count)
{
    dma_parameter_struct dp;

    dma_deinit(DMA0, DMA_CH0);
    dma_struct_para_init(&dp);
    dp.request = DMA_REQUEST_TIMER15_UP;
    dp.direction = DMA_MEMORY_TO_PERIPHERAL;
    dp.memory_addr = (uint32_t)src;
    dp.memory_inc = DMA_MEMORY_INCREASE_ENABLE;
    dp.memory_width = DMA_MEMORY_WIDTH_16BIT;
    dp.number = count;
    dp.periph_addr = (uint32_t)(TIMER15 + 0xE4U); /* DMA transfer buffer */
    dp.periph_inc = DMA_PERIPH_INCREASE_DISABLE;
    dp.periph_width = DMA_PERIPHERAL_WIDTH_16BIT;
    dp.priority = DMA_PRIORITY_ULTRA_HIGH;
    dma_init(DMA0, DMA_CH0, &dp);
    dma_circulation_disable(DMA0, DMA_CH0);
    dma_channel_enable(DMA0, DMA_CH0);
}

static void ws2812_build(void)
{
    /* Match the RoboPi2 reference driver (WS2812B-MINI-V3/W):
     * T0H 330 ns, T1H 650 ns, period 1.25 us, reset 300 us. */
    const uint16_t t0h = (uint16_t)(((uint64_t)SystemCoreClock * 330U) / 1000000000U);
    const uint16_t t1h = (uint16_t)(((uint64_t)SystemCoreClock * 650U) / 1000000000U);
    uint32_t idx = 0;

    for (uint32_t i = 0; i < LED_STRIP_LED_COUNT * 3U; ++i)
    {
        uint8_t value = ws2812_grb[i];
        for (int bit = 7; bit >= 0; --bit)
            ws2812_buf[idx++] = (value & (1U << bit)) ? t1h : t0h;
    }

    for (uint32_t i = 0; i < WS2812_RESET_SLOTS; ++i)
        ws2812_buf[idx++] = 0U;
}

void led_strip_init(void)
{
    for (uint32_t i = 0; i < sizeof(ws2812_grb); ++i)
        ws2812_grb[i] = 0U;

    ws2812_hw_init();
    ws2812_ready = 1U;
    led_strip_show();
}

void led_strip_set_all(uint8_t r, uint8_t g, uint8_t b)
{
    for (uint32_t i = 0; i < LED_STRIP_LED_COUNT; ++i)
    {
        ws2812_grb[i * 3U + 0U] = g;
        ws2812_grb[i * 3U + 1U] = r;
        ws2812_grb[i * 3U + 2U] = b;
    }
}

void led_strip_set_pixel(uint16_t index, uint8_t r, uint8_t g, uint8_t b)
{
    if (index >= LED_STRIP_LED_COUNT)
        return;
    ws2812_grb[index * 3U + 0U] = g;
    ws2812_grb[index * 3U + 1U] = r;
    ws2812_grb[index * 3U + 2U] = b;
}

void led_strip_show(void)
{
    uint32_t timeout = 5000000U;

    if (!ws2812_ready)
        return;

    ws2812_build();

    /* Preload bit 0, then let the first update load bit 1, so the frame does
     * not start with an extra low period (which would shift every pixel). */
    timer_disable(TIMER15);
    timer_counter_value_config(TIMER15, 0U);
    timer_channel_output_pulse_value_config(TIMER15, TIMER_CH_0, ws2812_buf[0]);
    dma_flag_clear(DMA0, DMA_CH0, DMA_FLAG_FTF);
    ws2812_dma_start(&ws2812_buf[1], WS2812_BITS + WS2812_RESET_SLOTS - 1U);
    timer_dma_enable(TIMER15, TIMER_DMA_UPD);
    timer_enable(TIMER15);

    while (dma_flag_get(DMA0, DMA_CH0, DMA_FLAG_FTF) == RESET && --timeout != 0U)
    {
    }

    timer_disable(TIMER15);
    timer_dma_disable(TIMER15, TIMER_DMA_UPD);
    dma_channel_disable(DMA0, DMA_CH0);
    dma_flag_clear(DMA0, DMA_CH0, DMA_FLAG_FTF);
    timer_channel_output_pulse_value_config(TIMER15, TIMER_CH_0, 0U);
}
