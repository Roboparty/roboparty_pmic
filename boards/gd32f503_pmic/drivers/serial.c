#include <rtthread.h>
#include <rtdevice.h>
#include "board.h"
#include "gd32f50x_gpio.h"
#include "gd32f50x_rcu.h"
#include "gd32f50x_usart.h"

/* GD32:
 *   uart0 -> USART0, PB6/PB7 (BMS 485, hardware direction)
 *   uart3 -> USART1, PA2/PA3 (host / RK3588, console)
 *   uart2 -> USART2, PC10/PC11 (aux)
 */
static struct rt_serial_device uart_dev[3];

static uint32_t uart_base(struct rt_serial_device *serial)
{
    if (serial == &uart_dev[0]) return USART0;
    if (serial == &uart_dev[1]) return USART1;
    return USART2;
}

static rt_err_t uart_configure(struct rt_serial_device *serial,
                               struct serial_configure *config)
{
    uint32_t usart = uart_base(serial);

    usart_disable(usart);
    usart_baudrate_set(usart, config->baud_rate);
    usart_word_length_set(usart, USART_WL_8BIT);
    usart_stop_bit_set(usart, USART_STB_1BIT);
    usart_parity_config(usart, USART_PM_NONE);
    usart_receive_config(usart, USART_RECEIVE_ENABLE);
    usart_transmit_config(usart, USART_TRANSMIT_ENABLE);
    usart_enable(usart);
    return RT_EOK;
}

static rt_err_t uart_control(struct rt_serial_device *serial, int cmd, void *arg)
{
    uint32_t usart = uart_base(serial);
    (void)arg;

    if (cmd == RT_DEVICE_CTRL_SET_INT)
        usart_interrupt_enable(usart, USART_INT_RBNE);
    else if (cmd == RT_DEVICE_CTRL_CLR_INT || cmd == RT_DEVICE_CTRL_CLOSE)
        usart_interrupt_disable(usart, USART_INT_RBNE);
    return RT_EOK;
}

static int uart_putc(struct rt_serial_device *serial, char c)
{
    uint32_t usart = uart_base(serial);
    while (usart_flag_get(usart, USART_FLAG_TBE) == RESET)
    {
    }
    usart_data_transmit(usart, (uint8_t)c);
    return 1;
}

static int uart_getc(struct rt_serial_device *serial)
{
    uint32_t usart = uart_base(serial);
    if (usart_flag_get(usart, USART_FLAG_RBNE) == RESET)
        return -1;
    return usart_data_receive(usart) & 0xFF;
}

static rt_ssize_t uart_dma_transmit(struct rt_serial_device *serial,
                                    rt_uint8_t *buf, rt_size_t size, int direction)
{
    (void)serial;
    (void)buf;
    (void)size;
    (void)direction;
    return -RT_ENOSYS;
}

static const struct rt_uart_ops uart_ops = {
    .configure = uart_configure,
    .control = uart_control,
    .putc = uart_putc,
    .getc = uart_getc,
    .dma_transmit = uart_dma_transmit,
};

static void uart_isr(struct rt_serial_device *serial)
{
    uint32_t usart = uart_base(serial);
    rt_interrupt_enter();
    if (usart_flag_get(usart, USART_FLAG_ORERR) == SET)
    {
        (void)usart_data_receive(usart);
    }
    else if (usart_flag_get(usart, USART_FLAG_RBNE) == SET)
    {
        rt_hw_serial_isr(serial, RT_SERIAL_EVENT_RX_IND);
    }
    rt_interrupt_leave();
}

void USART0_IRQHandler(void) { uart_isr(&uart_dev[0]); }
void USART1_IRQHandler(void) { uart_isr(&uart_dev[1]); }
void USART2_IRQHandler(void) { uart_isr(&uart_dev[2]); }

static void uart_gpio_init(void)
{
    rcu_periph_clock_enable(RCU_GPIOA);
    rcu_periph_clock_enable(RCU_GPIOB);
    rcu_periph_clock_enable(RCU_GPIOC);

    /* USART0: PB6 TX / PB7 RX, AF0 */
    gpio_af_set(GPIOB, GPIO_AF_0, GPIO_PIN_6 | GPIO_PIN_7);
    gpio_mode_set(GPIOB, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_6 | GPIO_PIN_7);
    gpio_output_options_set(GPIOB, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL2, GPIO_PIN_6 | GPIO_PIN_7);

    /* USART1: PA2 TX / PA3 RX, AF0 */
    gpio_af_set(GPIOA, GPIO_AF_0, GPIO_PIN_2 | GPIO_PIN_3);
    gpio_mode_set(GPIOA, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_2 | GPIO_PIN_3);
    gpio_output_options_set(GPIOA, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL2, GPIO_PIN_2 | GPIO_PIN_3);

    /* USART2: PC10 TX / PC11 RX, AF0 */
    gpio_af_set(GPIOC, GPIO_AF_0, GPIO_PIN_10 | GPIO_PIN_11);
    gpio_mode_set(GPIOC, GPIO_MODE_AF, GPIO_PUPD_PULLUP, GPIO_PIN_10 | GPIO_PIN_11);
    gpio_output_options_set(GPIOC, GPIO_OTYPE_PP, GPIO_OSPEED_LEVEL2, GPIO_PIN_10 | GPIO_PIN_11);
}

void rt_hw_serial_init(void)
{
    struct serial_configure config = RT_SERIAL_CONFIG_DEFAULT;
    static const char *names[3] = { "uart1", "uart3", "uart2" };
    static const uint32_t clocks[3] = { RCU_USART0, RCU_USART1, RCU_USART2 };
    static const IRQn_Type irqs[3] = { USART0_IRQn, USART1_IRQn, USART2_IRQn };

    uart_gpio_init();

    for (uint32_t i = 0; i < 3U; ++i)
    {
        rcu_periph_clock_enable(clocks[i]);
        uart_dev[i].ops = &uart_ops;
        uart_dev[i].config = config;
        rt_hw_serial_register(&uart_dev[i], names[i],
                              RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX, RT_NULL);
        NVIC_SetPriority(irqs[i], 6);
        NVIC_EnableIRQ(irqs[i]);
    }
}
