#include <rtthread.h>
#include <rtdevice.h>

#include "bsp.h"
#include "bms.h"

/* GF BMS: Modbus RTU slave on the 485 bus.
 * Register map follows the Linux daemon (src/drivers/gf485/protocol.cpp):
 *   114: voltage/current/temperature/... (20 regs)
 *   116: SOC x100 (first reg), 117: SOH, 129: cycles
 * This MCU layer only needs SOC and SOH, so it reads 116 and 117.
 */
#define GF_BAUD          115200U
#define GF_SLAVE_ADDR    0x03U
#define GF_TIMEOUT_MS    500U
#define GF_REG_SOC       116U
#define GF_REG_SOH       117U

static rt_device_t gf_dev;

static uint16_t gf_crc16(const uint8_t *buf, uint16_t len)
{
    uint16_t crc = 0xFFFFU;

    for (uint16_t i = 0; i < len; i++)
    {
        crc ^= buf[i];
        for (uint8_t bit = 0; bit < 8U; bit++)
        {
            if (crc & 1U)
            {
                crc = (uint16_t)((crc >> 1) ^ 0xA001U);
            }
            else
            {
                crc >>= 1;
            }
        }
    }

    return crc;
}

static void gf_flush(void)
{
    uint8_t byte;

    while (rt_device_read(gf_dev, 0, &byte, 1) == 1)
    {
    }
}

static int gf_read_register(uint16_t reg, uint16_t *value)
{
    uint8_t req[8];
    uint8_t resp[7];
    uint16_t crc;
    uint16_t got = 0U;
    uint32_t start;

    if (gf_dev == RT_NULL)
    {
        return -1;
    }

    req[0] = GF_SLAVE_ADDR;
    req[1] = 0x03U;
    req[2] = (uint8_t)(reg >> 8);
    req[3] = (uint8_t)(reg & 0xFFU);
    req[4] = 0U;
    req[5] = 1U;
    crc = gf_crc16(req, 6U);
    req[6] = (uint8_t)(crc & 0xFFU);
    req[7] = (uint8_t)(crc >> 8);

    gf_flush();
    if (rt_device_write(gf_dev, 0, req, sizeof(req)) != sizeof(req))
    {
        return -1;
    }

    start = bsp_tick_get();
    while ((bsp_tick_get() - start) < GF_TIMEOUT_MS && got < sizeof(resp))
    {
        if (rt_device_read(gf_dev, 0, &resp[got], 1) == 1)
        {
            got++;
        }
        else
        {
            rt_thread_mdelay(1);
        }
    }

    if (got != sizeof(resp))
    {
        return -1;
    }
    if (resp[0] != GF_SLAVE_ADDR || resp[1] != 0x03U || resp[2] != 2U)
    {
        return -1;
    }
    crc = gf_crc16(resp, 5U);
    if ((resp[5] | ((uint16_t)resp[6] << 8)) != crc)
    {
        return -1;
    }

    *value = (uint16_t)(((uint16_t)resp[3] << 8) | resp[4]);
    return 0;
}

int bms_init(void)
{
    struct serial_configure cfg = RT_SERIAL_CONFIG_DEFAULT;

    gf_dev = rt_device_find("uart1");
    if (gf_dev == RT_NULL)
    {
        return -1;
    }

    cfg.baud_rate = GF_BAUD;
    cfg.data_bits = DATA_BITS_8;
    cfg.stop_bits = STOP_BITS_1;
    cfg.parity = PARITY_NONE;
    cfg.bufsz = 64U;

    if (rt_device_control(gf_dev, RT_DEVICE_CTRL_CONFIG, &cfg) != RT_EOK ||
        rt_device_open(gf_dev, RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_RDWR) != RT_EOK)
    {
        return -1;
    }

    gf_flush();
    return 0;
}

int bms_read_soc(uint16_t *soc)
{
    uint16_t raw;

    if (soc == RT_NULL || gf_read_register(GF_REG_SOC, &raw) != 0)
    {
        return -1;
    }

    *soc = (uint16_t)(raw / 100U);
    return 0;
}

int bms_read_soh(uint16_t *soh)
{
    return (soh == RT_NULL) ? -1 : gf_read_register(GF_REG_SOH, soh);
}
