# stm32f103_charger board (RBE-PWR-140WCHG V1.0)

Independent board target for the 140 W charger back-hub, built from
`techreport/SCH_Schematic2_1_2026-12-11.pdf` (STM32F103C8T6, 2-page schematic,
"充电器final").

The hardware is the charger/full variant of the STM32F103 PMIC. It replaces the
older `stm32f103_pmic` "left layout" and always includes the OLED, SPI flash,
TWS BMS and RGB LED; the `PMIC_STM32_LEFT` switch is not used here.

## Hardware

- MCU: STM32F103C8T6, 8 MHz HSE, 72 MHz core (same clock tree as the other
  STM32F103 target)
- Input: USB-C PD (CH224A) + 8 V rail, LM5122 boost to the battery
- 485: MAX13487EESA auto-direction transceiver on USART1 (PA9/PA10)
- Host console: USART3 (PB10/PB11), 115200 8N1
- Sensors: INA139 input current, TMP100 (0x48) board temperature
- UI: 12864 OLED on PB1/PB2, KEY1 on PA5, RGB LED, buzzer, IR pair
- Storage: W25Q128 on SPI2, CS = PB12

## Pin map (sheet "STM32核心")

| Pins | Net | Firmware use |
| --- | --- | --- |
| PA0 / PA1 / PA2 | I_IN / U_BAT / U_IN | ADC1_IN0/1/2, gains 0.4536 / 0.0449 / 0.0909 |
| PA3 | ICTRL | TIM2_CH4, R38/R34/C30 low-pass into the boost current control |
| PA4 | Buzzer | GPIO |
| PA5 | KEY1 | GPIO input |
| PA6 / PA7 / PB0 | RGB B / R / G | TIM3_CH1/2/3 |
| PA8 | FAN | TIM1_CH1, 100 Hz |
| PA9 / PA10 | USART1_TX / RX | MAX13487 485 battery link |
| PA13 / PA14 | SWDIO / SWCLK | SWD |
| PB1 / PB2 | OLED_SCL / OLED_SDA | software I2C |
| PB3 | EN (R48 1 k) | charge enable |
| PB4 | BATINS | battery-insert detect |
| PB6 / PB7 | IR_REC / IR_EM | IR receiver / emitter |
| PB8 / PB9 | SCL / SDA | CH224 + TMP100 I2C |
| PB10 / PB11 | USART3_TX / RX | host console |
| PB12 / PB13 / PB14 / PB15 | FLASH_CE / SPI_CLK / SPI_MISO / SPI_MOSI | W25Q128 |

Unused: PC13-PC15, PA11/PA12/PA15, PB5.

## Build

```sh
cmake -S boards/stm32f103_charger/bootloader -B boards/stm32f103_charger/bootloader/build -G Ninja
cmake --build boards/stm32f103_charger/bootloader/build -j 4

cmake -S boards/stm32f103_charger -B boards/stm32f103_charger/build/Release -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE=boards/stm32f103_charger/cmake/gcc-arm-none-eabi.cmake \
  -DCMAKE_BUILD_TYPE=Release
cmake --build boards/stm32f103_charger/build/Release -j 4
```

Outputs: `bootloader/build/boot.{bin,hex}` and
`build/Release/ChargeBAT_charger.{bin,hex}`. The application reports
`FW_VER:1.3.1-charger`.

## Flash layout

| Region | Address | Size |
| --- | --- | --- |
| bootloader | `0x08000000` | 4 KiB |
| application | `0x08001000` | up to `0x0800FC00` (59 KiB, `OTA_MAX_SIZE`) |
| config | top of Flash | 1 KiB |

The bootloader validates the OTA image in W25Q128 (CRC32) and copies it into
internal Flash; there is no second application slot and no automatic rollback.
Keep SWD available for recovery.

## Status

Application and bootloader compile, but **nothing has been run on this PCB**.
Charging stays disabled (`EN` low, `CHG_EN:0`) until the boost/feedback values
and the battery protocol are checked on hardware. The charge-current loop and
the OLED/BMS paths inherited from `stm32f103_pmic` still need bench validation
on this board.

## Relation to `stm32f103_pmic`

`stm32f103_pmic` keeps both the old "left" layout and this charger layout behind
`PMIC_STM32_LEFT`. This target is a frozen copy of the charger layout with the
option removed, so the two can diverge without breaking the legacy board.
