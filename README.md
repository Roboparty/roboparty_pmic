# GD32F503 背板电源管理（PMIC）

> GD32F503VET6 参考充电固件使用 RT-Thread 5.3.0；引脚由软件先定义，尚无对应实板确认。

| 状态 | MCU | RTOS | 对外接口 |
| --- | --- | --- | --- |
| 可交叉编译，未做 GD32 实板验证 | GD32F503VET6 / Cortex-M33 | RT-Thread 5.3.0 | 115200 UART 命令、内部 Flash OTA |

原规划是采集背板 12 V / 24 V / 48 V 输出电压、管理主副 BMS、提供 Modbus 数据及 SPI Flash 日志。当前 GD32 参考镜像实现的是 USB-PD 充电控制和文本串口协议，不包含这些原规划模块。

> 本次新增的 `boards/gd32f503_pmic/CMakeLists.txt` 可链接 bootloader 和充电应用。下文原有 BMS/Modbus/SPI Flash 架构仍是另一套设计目标，不能据此认为这些功能已进入 GD32 充电镜像。默认构建会强制保持充电 EN 关闭；仅当实板引脚、ADC 分压和带载保护验证完成后，才可用 `-DPMIC_GD32_HARDWARE_VERIFIED=ON` 重新构建。GitHub Release 另需仓库变量 `GD32_HARDWARE_VERIFIED=true`，避免发布未验证镜像。

## 当前状态

### RPO nRF5340 板级移植

`boards/nrf5340_pmic` 对应 `Altium_RPO优化_2026-11-26.zip` 中
`BMS-switch.schdoc` 的 U2 E83-2G4M03S 模块，采用 Zephyr 应用核工程。
当前是只读 bring-up：USB CDC 周期遥测，以及同一 CDC 上的只读命令
`help` / `version` / `status` / `temp` / `button` / `recover` /
`eeprom <offset> <len>`
（offset 0..2047，len 1..128）；启动时读 TMP112 和 24LC16B 前 16 字节，
并对 SCUD BMS 协议编解码做一次自检（不访问 BMS 总线）；`status` 同时
报告 `hwinfo` 复位原因和 `bms_proto` 自检结果；10 s 硬件看门狗由主循环喂狗，
状态行报告 `wdt=ok/error`。温度按策略输出 `temp_state=ok/warn/invalid/unavailable`
并维护连续失败计数 `temp_fail_streak` 和总体 `health=ok/degraded`。
复用板级 `inc/app_charge_policy.h`（各板一份），没有运行旧板 CH224 充电流程。
BMS 协议编解码已就绪，但 UART 传输层仍需先解决 MAX13487E RO 电平；
网络核、BLE、OTA、EEPROM 写入、WS2812 及 BMS 收发尚未启用。

| 信号 | nRF 引脚 | 当前行为 |
| --- | --- | --- |
| TMP112 SCL / SDA | P1.03 / P1.02 | 100 kHz I2C，地址 0x48，只读 |
| 24LC16B EEPROM | P1.03 / P1.02 | 同总线地址 0x50，只读，支持 `eeprom` 命令，不写入 |
| SW2 | P0.31 | 输入，报告实际读数或错误 |
| MX74502 EN/UVLO | P1.14 | 配置为低电平，不提供使能命令 |
| 其余待核对控制 / RGB | P1.15、P0.29、P0.30、P0.09 | 输入，不驱动 |
| BMS RX / TX | P0.19 / P0.20 | UART 禁用，报告 unavailable；协议编解码自检通过 |
| ADC1 / ADC2 / ADC_C | P0.05 / P0.06 / P0.27 | ADC 禁用，报告 unavailable |

引脚依据为上述原理图的 U2：完整 65 脚对照见
[`bsp/pinout.csv`](boards/nrf5340_pmic/bsp/pinout.csv)，固件数字定义见
[`bsp/pinout.h`](boards/nrf5340_pmic/bsp/pinout.h)，`app.overlay` 用 `#include "bsp/pinout.h"` 引用。
CSV 的 `unconnected_on_sheet` 只表示该原理图页未接线，不表示已经核验 PCB 或模块内部连接。
U2.34 / U2.35 在原图符号中名称为空，P1.03 / P1.02 来自
[Ebyte 模块引脚表](https://www.ebyte.com/product/1934.html)。

- CN6：1=GND、2=3V3_2、3=SCL、4=SDA；总线连接 U41 TMP112 和 U42 24LC16B。
- SWD：U2.2=SWDIO1 接 U9.3；U2.3=SWCLK1 接 U9.4；U2.1=RST。
- USB：U2.9=D+、U2.18=D-，分别接 USB2_DP / USB2_DN；U2.10=VBUS 接 5V_3。
- 电源：U2.21 VDD_HV=5V_3，U2.23 VDD_nRF=3V3_2；供电模式仍待确认。
- U2.8 P0.04/AIN0 已接 GND，不得分配成输出或空闲 ADC。
- P0.29 / P0.30 仅确认连接 U15 / U19，保留原网络名，不将其猜定为风扇等功能。
- ADC1 / ADC2 经 R48 / R42（100Ω）来自 U1 SL2177 运放输出，U1 由 5V_3 供电；
  ADC_C 来自 U37 INA180 输出。运放输出可能超过 nRF 的 3.3V 输入上限，
  在分压/增益确认前保持 ADC 禁用。

工程使用 `nrf5340dk/nrf5340/cpuapp` 的 SoC 启动支持加自定义 overlay，
禁用 DK LED、按键、PWM、QSPI 等板载外设，避免占用 RPO 电源控制引脚。
这不是已完成硬件验证的独立板定义。当前 USB 配置面向 Zephyr 新 USB 栈，
不同 NCS/Zephyr 版本需要重新检查 Kconfig 和设备树兼容性。

已在 Zephyr `v4.5.0-3203-g29d3d75b7ef6`、SDK 1.0.1 / GCC 14.3.0
完成交叉编译，生成 ELF、BIN、HEX；FLASH 使用 76,504 B，RAM 使用 18,144 B。
TMP112 解码、十六进制编码、命令解析和 SCUD BMS 帧/CRC 曾在主机上验证通过；
板级测试源码已按仓库清理方案删除，CI 只保留 nRF Zephyr 固件构建。
（固定 Zephyr `29d3d75b7ef6` 和 Zephyr CI 镜像 `ci:v0.30.0`）。
尚未烧录或验证 USB 枚举、温度、按键、EEPROM 和 CDC 命令实板行为。

在已配置的 Zephyr 工作区中构建，输出放组合仓库的 `test/tmp/`：

```bash
west build -b nrf5340dk/nrf5340/cpuapp \
  /home/robo/roboparty_repo/hex/roboparty_pmic/boards/nrf5340_pmic \
  -d /home/robo/roboparty_repo/test/tmp/nrf5340-pmic-build
```

也可设置 `ZEPHYR_BASE` 并激活对应 Python 环境后运行
`bash boards/nrf5340_pmic/build.sh`；默认输出同上，`PMIC_BUILD_DIR` 可覆盖输出目录。

上电前仍需解决 MAX13487E 的 5 V RO 电平、模拟采样输入范围，以及
VDD_HV 与外部 VDD_nRF 的供电关系；禁用外设不能保护管脚免受外部过压。
固件构建成功不代表上述电气问题已解决，也不代表实板功能验证通过。

### ESP32-S3 微雪版本

`boards/esp32s3_pmic` 对应 `weuxue.zip` 中 `RPO微雪版本` 的 ESP32-S3 页（第 5 页），
是 ESP-IDF 工程，不是 GD32/nRF 的 RT-Thread 路径。硬件为 ESP32-S3-LR1121
（含 LoRa）、CH340N USB 串口、MAX13487E BMS RS-485、MX74502 + BLP02N08
48V 输出开关、TMP112、24LC16B、OLED、RGB LED、WS2812 和按键。

| 项目 | 定义 |
| --- | --- |
| BMS UART | UART1，GPIO1/2，115200，SCUD `0x61/0x31`（可切 TWS Modbus） |
| Host UART | UART2，GPIO3/4 经 CH340N，115200，`CMD:args;` 文本协议 |
| I2C | GPIO10/11，400 kHz；TMP112 0x48、24LC16B 0x50、OLED 0x3C；总线超时后 9 时钟恢复 |
| ADC | GPIO5 为 5V（30k/20k），GPIO6 为 48V（1M/62k），均经 SL8551 缓冲 |
| 48V 输出 | GPIO14 -> U52 `EN/UVLO`，默认关闭 |
| RGB / 按键 | GPIO7/8/9 共阳 RGB（LEDC 反相）、GPIO12/13 按键 |
| LoRa | LR1121 模块内部 SPI：CS 42、CLK 40、MOSI 45、MISO 46、RST 39、BUSY 41、IRQ 38 |
| WS2812 | GPIO18，默认 8 像素（可 1~32），与 RGB 同步 |

固件版本 `0.7.0-esp32`。`pmic` 任务每秒采样 5V/48V/温度并做故障判定；
`bms` 任务轮询 BMS；`host` 任务处理 CH340 串口命令；`ui` 任务刷新 OLED、
按键和 RGB；`lora` 任务初始化 LR1121，DIO 中断唤醒并以 100 ms 兜底轮询。

- OLED 显示 2 页：状态页和 BMS/LoRa 详情页；按键 1 短按翻页、长按清急停；
  按键 2 短按切 RGB 模式、长按通过 LoRa 发 `STATUS`。
- 24LC16B 按 2 KB、256 B 块地址和 16 B 页写处理；地址 0 的 8 字节配置带
  magic/version/CRC16，损坏时回默认值。
- LoRa 使用 868 MHz、SF7/BW125、14 dBm、私有同步字 `0x12`、显式头、CRC 开、
  固定 64 字节空口载荷；应用层 v3 帧含 magic/版本/类型/seq/源 ID/目的 ID/
  长度和 8 字节 HMAC-SHA256 MIC。急停帧另带 32 位 token（`LORA_ESTOP_TOKEN`），
  接收端回 ACK，发送端最多重试 3 次；重复帧 5 s 内不重复触发。急停会锁存并
  立即关闭 48V，直到主机 `LORA_ESTOP_CLR;` 或按键 1 长按。`LORA_TX` 支持
  最多 128 B 文本，超过单帧时按 3 片自动分片；接收端 10 s 内重组，`LORA_LAST;`
  读取完整最后一条文本。`LORA_PING;` 发 PING/PONG 往返测试，返回毫秒数。
- LoRa 密钥通过 `LORA_KEY:<32..64 hex>;` 写入 NVS（16~32 字节），
  `LORA_KEY_INFO;` 只报告是否已配置。未配置时使用固件内置默认密钥，
  正式部署必须两端重新配置。
- 48V 输出默认关闭，`OUT_EN:1;` 需要 BMS 在线且无告警、温度低于 80°C、
  5V 在 4.5~5.5V、采样未过期；使能后上述条件失效、48V 超出 30~60V、收到
  LoRa 急停或进入 OTA 会自动关闭。
- OTA 使用 ESP-IDF 双分区，主机通过 CH340 发 `OTA_BEGIN/OTA_DATA/OTA_END`；
  上传期间强制关闭 48V，成功后切换启动分区并重启。已启用 bootloader 回滚：
  新固件启动 5 s 后检查 pmic 任务已运行，再调用
  `esp_ota_mark_app_valid_cancel_rollback()`；期间崩溃或任务未启动则保持回退。
- 48V 跳闸和 LoRa 急停会写入 24LC16B 故障记录（次数、最后 fault、uptime），
  `FAULT_LOG;` 读取，`FAULT_CLR;` 清零。
- BMS 告警默认全掩码 `0xFFFF`，即任何告警都阻止 48V 使能；`BMS_MASK:<hex>;`
  可按位屏蔽未知告警，设置写入 EEPROM。

主机命令：`SYS_INFO;`、`MEAS;`、`BMS_INFO;`、`BMS_CELLS;`、`BMS_RAW;`、`LORA_INFO;`、`LORA_TX:<text>;`、
`LORA_ESTOP;`、`LORA_KEY:<hex>;`、`LORA_KEY_INFO;`、`LORA_LAST;`、`LORA_PING;`、
`LORA_ESTOP_CLR;`、
`OUT_EN:1/0;`、`OUT_STATE;`、
`EEPROM_READ:<addr>,<len>;`、`EEPROM_WRITE:<addr>,<hex>;`、`OLED_PAGE:0/1;`、
`OLED_INFO;`、`RGB:<r>,<g>,<b>;`、`RGB_MODE:0..4;`、`RGB_STATE;`、
`WS2812:<1..32>;`、`WS2812_STATE;`、`BTN_INFO;`、
`OTA_BEGIN:<size>,<crc32>;`、`OTA_DATA:<offset>,<hex>;`、`OTA_END;`、`OTA_ABORT;`、
`OTA_STATUS;`、`FAULT_LOG;`、`FAULT_CLR;`、`BMS_MASK:<hex>;`、`SN_GET;`、
`PROTO_INFO;`、`HEALTH;`、`REBOOT:1;`、`FW_VER;`、`HELP;`。响应为
`KEY:value;` 形式。

OTA 上传脚本：

```bash
python3 scripts/pmic_ota.py esp32 /dev/ttyUSB0 \
  boards/esp32s3_pmic/build/roboparty_pmic_esp32s3.bin
```

`drivers/lr1121`、`drivers/{gpio,spi}.{c,h}` 和 `app/src/lr1121_config.c` 来自
Waveshare `ESP32-S3-LR1121-XF` 官方示例（Apache-2.0；Semtech 驱动为 Clear BSD），
已按 HF 868 MHz、CRC 开、64 字节空口载荷、应用层 v3 帧和 HMAC-SHA256 MIC 调整。

构建（ESP-IDF 6.0.2 已验证）：

```bash
source /home/robo/esp/esp-idf/export.sh
cd /home/robo/roboparty_repo/hex/roboparty_pmic/boards/esp32s3_pmic
/home/robo/.espressif/python_env/idf6.0_py3.10_env/bin/python3 \
  /home/robo/esp/esp-idf/tools/idf.py build
```

注意：48V 分压接在 `48VOUT` 输出侧，使能前无法用它确认输入电压；54.6V 时
约 3.19V，接近 ESP32-S3 12dB 衰减的 ADC 上限，满电附近可能饱和。上述状态机
与阈值尚未做实板验证。OLED 初始化、EEPROM 块地址、
LoRa 天线/频段和急停链路同样未实板验证。烧录前仍需确认板卡供电、BMS 协议
和 48V 负载侧安全。

### GD32 参考实现

| 模块 | 状态 | 说明 |
| --- | --- | --- |
| 板级启动 / SysTick / 控制台 | 编译通过，未实测 | `boards/gd32f503_pmic/board.c`，USART0 注册为 `uart3` |
| 充电 ADC / PWM / GPIO / UART 协议 | 编译通过，未实测 | 复用 STM32 左板应用，GD32 驱动位于 `boards/gd32f503_pmic/drivers/` |
| 内部 Flash OTA | 编译通过，未实测 | boot/app/staging/config 分区位于 512 KB Flash 内 |
| 芯片 UID / 固件版本 | 编译通过，未实测 | `SN_GET:1;` 读取 96 位 UID，版本为 `0.1.2-gd32`；`CHRG_INFO:1;` 包含只读 `CHG_FAULT:0/1;` |
| BMS `0x31` 查询与 CRC 校验 | 已实现 | `common/bms/bms_scud.c`（SCUD 485） |
| BMS `0x61` 查询 | 未实现 | 协议已约定，代码未实现 |
| 副 BMS 管理 | 未实现 | 型号与总线拓扑待确认 |
| SoC Modbus 从站 | 未实现 | 仅约定数据区布局 |
| 12 V / 24 V / 48 V ADC | 未启用 | 板级配置默认关闭，分压参数待定 |
| SPI Flash 日志 / OTA | 未启用 | 分区与磨损均衡策略待定 |
| 故障三帧确认策略 | 设计完成，未实现 | 见[故障策略](#故障策略) |
| 可链接固件 | 已生成，未烧录 | GD32 bootloader 与 `ChargeBAT_GD32.bin` |

## 原规划系统架构

```mermaid
flowchart LR
    DBG[调试 PC] ---|UART0 PA9/PA10| PMIC
    MBMS[主 BMS<br/>0x61 / 0x31] -->|RS-485| PMIC
    SBMS[副 BMS<br/>拓扑待定] -.->|RS-485| PMIC
    PMIC[GD32F503 PMIC<br/>RT-Thread] -->|Modbus RTU 从站| SOC[RK3588 SoC]
    PMIC --> FLASH[SPI Flash<br/>日志 / OTA]
    ADC[12 V / 24 V / 48 V<br/>ADC 采样] --> PMIC
    PMIC --> LED[状态指示]
```

## 硬件平台

| 项目 | 定义 | 依据 |
| --- | --- | --- |
| MCU | GD32F503，Cortex-M33 | `boards/gd32f503_pmic/CMakeLists.txt` |
| Flash / SRAM | 512 KB / 64 KB | [GD32F503VET6 数据手册](https://www.gd32mcu.com/data/documents/datasheet/GD32F503xx_Datasheet_Rev0.9RC6.pdf)与链接脚本 |
| 封装 | QFN64 | 同上 |
| RTOS | RT-Thread 5.3.0 | `boards/gd32f503_pmic/inc/rtconfig.h`（`RT_VER_NUM 0x50300`） |
| 主机串口 | USART1，115200 8N1 | PA2/PA3，注册为 `uart3` |
| 主 BMS | 飞毛腿（SCUD）21700 电池包，UART 转 RS-485 | 项目设计 |
| 副 BMS | 待选型 | 项目设计 |
| SoC | RK3588，UART + Modbus RTU | 项目设计 |
| 输出采集 | 12 V、24 V、48 V 三路 ADC | 项目设计 |
| 外部存储 | SPI Flash | 项目设计 |

## 引脚分配

以下是新充电应用的软件引脚约定，尚无 GD32 原理图。旧 GD32E503 模板的 `Kconfig`/`SConscript` 已删除，该 CMake 工程以板级 `CMakeLists.txt`、`inc/rtconfig.h` 和 `pinout.h` 为准。

### 已配置

| 用途 | 信号 | 外设 | 引脚 | 复用 | 固件配置 |
| --- | --- | --- | --- | --- | --- |
| 主机串口 TX | UART_TX | USART0 | PA9 | AF0 | `uart3` |
| 主机串口 RX | UART_RX | USART0 | PA10 | AF0 | `uart3` |
| 充电电流采样 | CHRG_I | ADC0 | PA0 | 模拟 | `bsp_adc_values[0]` |
| 电池电压采样 | BAT_V | ADC0 | PA1 | 模拟 | `bsp_adc_values[1]` |
| 充电输入采样 | CHRG_V | ADC0 | PA2 | 模拟 | `bsp_adc_values[2]` |
| 充电电流控制 | ICTRL | TIMER16_CH1 | PA3 | AF2 | PWM，上电 0 |
| 充电红/绿灯 | LED_R / LED_G | GPIO | PA4 / PA5 | GPIO | 高电平亮 |
| 电池绿/红灯 | BAT_G / BAT_R | GPIO | PA6 / PA7 | GPIO | 高电平亮 |
| 风扇 | FAN | TIMER0_CH0 | PA8 | AF1 | PWM |
| 充电使能 | CHG_EN | GPIO | PB3 | GPIO | 高电平使能，上电低 |
| PD 与温度 I2C | SCL / SDA | GPIO | PB8 / PB9 | 开漏 | CH224 / TMP100 软件 I2C |

串口参数为 115200 baud、8N1。该软件约定要求外部 8 MHz HXTAL、与 STM32 左板相同的 ADC 分压比及外部电源电路；这些硬件条件尚未核对。

### 调试接口

| 用途 | 信号 | 引脚 | 说明 |
| --- | --- | --- | --- |
| SWD 调试 | SWDIO | PA13 | 芯片默认调试口，最终以数据手册为准 |
| SWD 调试 | SWCLK | PA14 | 同上 |

### 原规划待分配（不属于参考充电镜像）

| 用途 | 信号 | 建议外设 | 引脚 | 说明 |
| --- | --- | --- | --- | --- |
| 主 BMS 通信 | BMS_TX / BMS_RX | USART1 | TBD | 外接 RS-485 收发器，115200 8N1 |
| RS-485 方向控制 | RS485_DE / RE | GPIO | TBD | 发送时拉高，接收时拉低 |
| 副 BMS 通信 | TBD | TBD | TBD | 与主 BMS 共用总线或独立 UART，待确认 |
| RK3588 SoC 通信 | SOC_TX / SOC_RX | USART2 | TBD | Modbus RTU 从站 |
| SPI Flash | SCK / MOSI / MISO / CS | SPI1 | TBD | 日志、OTA 镜像 |
| 12 V 输出采样 | ADC_12V | ADC0 | TBD | 分压后必须限制在 0～3.3 V |
| 24 V 输出采样 | ADC_24V | ADC0 | TBD | 同上 |
| 48 V 输出采样 | ADC_48V | ADC0 | TBD | 同上，按最高电压留裕量 |
| 充电通路控制 | CHG_EN | GPIO | TBD | 故障策略要求，具体信号名以原理图为准 |
| 状态指示 | LED_RUN / LED_FAULT | GPIO | TBD | 数量与颜色待定 |

板上连接器位号、线序和线束定义尚未在本仓库中记录，需由原理图与线束图补充。

## 通信协议

### 主 BMS：RS-485

串口参数为 115200 baud、8N1、高字节优先。

```text
FE FE | CMD | LEN | DATA[LEN] | CRC16_H | CRC16_L | BB
```

CRC 覆盖 `CMD + LEN + DATA`，使用 CRC16-CCITT（等价于 CRC-16/XMODEM），初值 `0`，多项式 `0x1021`。校验向量：`"123456789"` → `0x31C3`。

| 命令 | 含义 | 状态 |
| --- | --- | --- |
| `0x61` | BMS 通用信息查询 | 未实现 |
| `0x31` | 电池信息汇总查询 | 已实现，默认 1 s 轮询 |

`0x31` 响应前 11 字节的解析如下，帧内其余字节暂未使用：

| 偏移 | 字段 | 类型 | 单位 |
| ---: | --- | --- | --- |
| 0–1 | 电压 | `u16` | mV |
| 2–3 | 电流 | `i16` | mA |
| 4–5 | 温度 | `i16` | 0.1 °C |
| 6 | SOC | `u8` | % |
| 7–10 | 保护状态 | `u32` | 位域 |

### SoC：Modbus

MCU 作为 Modbus RTU 从站，地址为 `0x01`，响应 RK3588 的读取请求。

| 数据区 | 起始地址 | 长度 |
| --- | ---: | ---: |
| 主 BMS 通用信息 | `0x00` | 30 字节 |
| 主 BMS 信息汇总 | `0x1E` | 39 字节 |
| 输出电压 | `0x45` | 12 字节 |
| LED 信息 | 待定 | 待定 |

> 上述地址按字节偏移定义。标准 Modbus 以 16 位寄存器寻址，寄存器宽度、字节序、功能码（`0x03`/`0x04`）和异常响应仍需确认并实现。

## 故障策略

通信故障采用三帧确认：连续三帧 CRC 错误或超时确认故障，连续三帧正常确认恢复。

| 故障 | 故障行为 | 恢复行为 |
| --- | --- | --- |
| SoC 通信 | 写入 `flash_log`，暂停向 SoC 发送数据 | 记录恢复并恢复通信 |
| 主 BMS 通信 | 保持最后有效数据，禁止相关充电路径 | 恢复数据更新并允许充电 |
| 主 BMS 状态 | 记录故障，按策略禁止充电 | 故障清除后记录恢复 |
| 副 BMS 通信 | 保持最后有效数据，禁止相关充电路径 | 连续三帧正常后恢复 |
| Flash 存储 | 向 SoC 报告存储失败 | 连续三次成功后报告恢复 |
| 输出电压 | 写入 `exception_log` | 回到恢复阈值后记录恢复 |

该表为设计目标，尚未在代码中实现。

## 日志与 OTA

SPI Flash 计划保存 `routine_log`、`exception_log`、`MCU_OTA_BIN` 以及主副 BMS 升级镜像。运行日志周期写入，故障事件立即写入。日志字段包括 `ts`、`type`、`level`、`module`、`event`、`msg` 和 `detail`。

参考充电镜像使用 GD32 内部 Flash 的 boot/app/staging/config 分区实现 MCU OTA；主副 BMS OTA、SPI Flash 日志、签名校验和失败回滚仍未实现。

各板分区表放在 `boards/<board>/partitions.csv`：ESP32 保持 ESP-IDF 的
`Name,Type,SubType,Offset,Size,Flags` 格式，其余板为
`name,area,offset,size,note`。`python3 scripts/pmic_ota.py layout` 打印全部分区，
并与链接脚本、`ota_partition.h`、`app_config.h`、`ota.h` 交叉校验（CI 同样执行）。

## 工程结构

```text
boards/
  gd32f503_pmic/       GD32 充电应用（app/bsp/drivers/bootloader/linker_scripts）
  stm32f103_pmic/      STM32F103 主机 PMIC（PMIC_STM32_LEFT 左右两种布局）
  stm32f103_charger/   RBE-PWR-140WCHG V1.0 充电板
  esp32s3_pmic/        ESP32-S3-LR1121（app/bsp/drivers + main）
  nrf5340_pmic/        E83-2G4M03S / nRF5340 bring-up（app/bsp/inc/src/tests）
common/bms/            BMS 接口 + SCUD/TWS/GF485/null 驱动
common/ota/            OTA 协议与存储接口
scripts/pmic_ota.py    merge / info / layout / stm32 / esp32
thirdparty/            GD32 SDK、CMSIS、BMS 参考实现（git submodule）
env.ps1                Windows 下的 RTT_ROOT / SDK 环境变量
PROJECT_LAYOUT.md      目录结构说明
```

子模块初始化：

```powershell
git submodule update --init --recursive
```

## 构建

依赖：`arm-none-eabi-gcc`、CMake、Ninja、RT-Thread 5.3.0 源码及仓库的 GD32 SDK 压缩包。Windows 可用 `D:\env\rt-thread-5.3.0\rt-thread-5.3.0` 设置 `RTT_ROOT`；CI 自动准备依赖。

```powershell
$env:RTT_ROOT = 'D:\env\rt-thread-5.3.0\rt-thread-5.3.0'
cmake -S boards/gd32f503_pmic/bootloader -B build-gd32-boot -G Ninja
cmake --build build-gd32-boot
cmake -S boards/gd32f503_pmic -B build-gd32-app -G Ninja `
  -DCMAKE_TOOLCHAIN_FILE=boards/gd32f503_pmic/cmake/gcc-arm-none-eabi.cmake
cmake --build build-gd32-app
```

产物为 `boot.bin/hex` 与 `ChargeBAT_GD32.bin/hex`。CI 同时打包 STM32F103C8 和 GD32F503 两份固件；GD32 默认镜像仅供软件验证，充电 EN 被强制关闭。没有实板验证时 Release 门禁保持关闭。

## 待确认项

硬件：

- 实板芯片是否采用参考目标 GD32F503VET6，晶振和电源是否匹配。
- 主副 BMS 型号、总线拓扑和 OTA 协议。
- 12 V、24 V、48 V 的 ADC 引脚、分压参数和采样周期。
- 输出电压过压、欠压和恢复阈值。
- 充电通路控制信号及板上连接器/线束定义。
- SPI Flash 型号、分区和磨损均衡策略。
- LED 数量、颜色与驱动方式。

软件：

- BMS `0x61` 查询与副 BMS 管理。
- Modbus 功能码、寄存器映射、时间戳同步和 LED 数据格式。
- 故障三帧确认状态机与充电禁止逻辑。
- 日志持久化、OTA 签名校验和失败回滚。
- 量产烧录流程。
- 完整固件链接与硬件在环验证。

## 相关文档

- [目录迁移说明](PROJECT_LAYOUT.md)
- [BMS 参考实现说明](thirdparty/roboparty_bms/README_CN.md)
