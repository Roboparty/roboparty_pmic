#include <rtthread.h>
#include <rtdevice.h>
#include "board.h"
#include "bsp.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_gpio.h"

static rt_uint8_t heap_buffer[16384] __attribute__((aligned(8)));

void rt_hw_board_init(void)
{
    SCB->VTOR = OTA_APP_ENTRY;

    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_GPIOC);
    rcu_periph_clock_enable(RCU_GPIOD);
    rcu_periph_clock_enable(RCU_GPIOE);

    /* Safe defaults: charging and switched rails off until SHP8808 is driven.
     * /CE is active-low and has a 10k pull-up to 3V3 (SIG sheet "Standby_BAT",
     * R29), so driving it HIGH keeps the charger disabled. */
    gpio_bit_set(GPIOB, GPIO_PIN_5);                /* SHP8808 /CE = disable */
    gpio_mode_set(GPIOB, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_5);
    gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL1, GPIO_PIN_5);

    gpio_bit_reset(GPIOA, GPIO_PIN_8 | GPIO_PIN_11); /* BAT_SW, 24V_EN (PA11) */
    gpio_mode_set(GPIOA, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_8 | GPIO_PIN_11);
    gpio_output_options_set(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL1, GPIO_PIN_8 | GPIO_PIN_11);

    gpio_bit_reset(GPIOB, GPIO_PIN_13 | GPIO_PIN_14); /* 12V_EN, FAN */
    gpio_mode_set(GPIOB, GPIO_MODE_OUTPUT, GPIO_PUPD_NONE, GPIO_PIN_13 | GPIO_PIN_14);
    gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL1, GPIO_PIN_13 | GPIO_PIN_14);

    /* ADC inputs: PB0 (48V), PB11 (NTC), PC0/1/2/4/5 rails. */
    gpio_mode_set(GPIOB, GPIO_MODE_ANALOG, GPIO_PUPD_NONE, GPIO_PIN_0 | GPIO_PIN_11);
    gpio_mode_set(GPIOC, GPIO_MODE_ANALOG, GPIO_PUPD_NONE,
                  GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_4 | GPIO_PIN_5);

    /* Presence/status inputs. */
    gpio_mode_set(GPIOC, GPIO_MODE_INPUT, GPIO_PUPD_PULLUP,
                  GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9); /* ID_CHG/ID_SBAT/DSG_DET/ID_MBAT */
    gpio_mode_set(GPIOB, GPIO_MODE_INPUT, GPIO_PUPD_NONE, GPIO_PIN_4 | GPIO_PIN_15); /* STAT, 24V_PG */
    gpio_mode_set(GPIOD, GPIO_MODE_INPUT, GPIO_PUPD_NONE, GPIO_PIN_15);             /* 12V_PG */
    gpio_mode_set(GPIOA, GPIO_MODE_INPUT, GPIO_PUPD_NONE, GPIO_PIN_10);             /* BAT_ID (PA10) */
    gpio_mode_set(GPIOA, GPIO_MODE_INPUT, GPIO_PUPD_NONE, GPIO_PIN_12);             /* GPIO4 (PA12) */

    rt_system_heap_init(heap_buffer, heap_buffer + sizeof(heap_buffer));
    rt_hw_serial_init();
    rt_console_set_device(RT_CONSOLE_DEVICE_NAME);
    SysTick_Config(SystemCoreClock / RT_TICK_PER_SECOND);
    NVIC_SetPriority(SysTick_IRQn, 15);
}

void SysTick_Handler(void)
{
    rt_interrupt_enter();
    rt_tick_increase();
    rt_interrupt_leave();
}

uint32_t bsp_tick_get(void)
{
    return (uint32_t)(rt_tick_get() * 1000U / RT_TICK_PER_SECOND);
}

void bsp_delay_ms(uint32_t ms)
{
    rt_thread_mdelay((rt_int32_t)ms);
}

int __io_putchar(int ch)
{
    rt_device_t dev = rt_device_find("uart3");
    if (dev != RT_NULL)
    {
        char c = (char)ch;
        rt_device_write(dev, 0, &c, 1);
    }
    return ch;
}

void Error_Handler(void)
{
    __disable_irq();
    for (;;)
    {
    }
}
