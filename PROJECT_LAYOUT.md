# roboparty_pmic project layout

The project follows the Roboparty GD32 USB-CAN layout while retaining the
RT-Thread 5.3.0 BSP build baseline:

- `common/bms`: BMS interface (`bms.h`) plus SCUD / TWS / GF485 / null
  implementations; `common/bms/CMakeLists.txt` compiles the driver selected by
  `PMIC_BMS_DRIVER=scud|tws|gf485|null`
- `common/ota`: OTA protocol and storage interface (`CMakeLists.txt` provides
  the `pmic_ota` interface library)
- `boards/<board>/app`: board application (`app/inc`, `app/src`,
  `CMakeLists.txt` -> `pmic_app`)
- `boards/<board>/bsp`: board HAL contract (`bsp.h`, `CMakeLists.txt` -> `pmic_bsp`)
- `boards/<board>/drivers`: board-level chip drivers (CH224, TMP100, I2C, OLED,
  KEY, LED strip, W25Q128; `CMakeLists.txt` -> `pmic_drivers`)
- `boards/<board>/{inc,src,bootloader,linker_scripts,cmake}`: board config,
  entry point, bootloader, linker scripts and toolchain
- `boards/<board>/bootloader`: board-local resident bootloader. Only the GD32
  and both STM32F103 boards have one; ESP32-S3 uses the ESP-IDF 2nd-stage
  bootloader (source in ESP-IDF, configured by `sdkconfig.defaults` +
  `partitions.csv`) and nRF5340 has no bootloader (Zephyr app entered at 0x0)
- `boards/<board>/partitions.csv`: flash map (internal Flash, W25Q128 staging,
  Zephyr app flash, ESP-IDF partition table). `python3 scripts/pmic_ota.py
  layout` prints it and checks it against the linker scripts,
  `ota_partition.h`, `app_config.h` and `ota.h`
- `boards/gd32f503_pmic`: GD32F503 BSP, pinout, linker and RT-Thread port
- `boards/stm32f103_pmic`: STM32F103 BSP, pinout, linker and RT-Thread port
- `boards/stm32f103_charger`: RBE-PWR-140WCHG V1.0 charger board (STM32F103C8,
  CH224A + LM5122 + MAX13487 + TMP100 + OLED + W25Q128); charger layout only
- `boards/nrf5340_pmic`: E83-2G4M03S / nRF5340 Zephyr application-core
  bring-up, RPO pin overlay and read-only USB/TMP112/button telemetry;
  reuses a copy of `inc/app_charge_policy.h`, with charging and unverified
  peripherals disabled. Zephyr keeps `CMakeLists.txt`, `prj.conf`,
  `app.overlay` and `build.sh` at the board root; code follows the common
  `app/` (console/HEX/SCUD decoders), `bsp/` (pinout + overlay include),
  `inc/`, `src/main.c` skeleton
- `boards/esp32s3_pmic`: ESP-IDF ESP32-S3-LR1121 monitor/control firmware
  (BMS RS-485, 5V/48V ADC, TMP112, 48V load switch, CH340 host protocol);
  `app/` adds OLED/24LC16B/RGB/WS2812 UI, PMIC core and `lora_app` around the
  vendored Waveshare/Semtech LR1121 driver (`drivers/lr1121`) for LoRa
  telemetry, ACK/retry and remote stop; `scripts/pmic_ota.py esp32` uploads
  firmware over CH340. ESP-IDF components map onto the same skeleton:
  `app/`, `bsp/`, `drivers/` are registered through `EXTRA_COMPONENT_DIRS`;
  `main/` is the ESP-IDF-required entry component and only holds `main.c`
- `scripts`: `pmic_ota.py` (merge / info / stm32 / esp32 firmware and flash
  operations)
- `thirdparty/GD32F50x_Firmware_Library_V1.0.3`: exact F503 vendor SDK
- `thirdparty/STM32CubeF1-v1.8.7.zip`: ST CMSIS core package (vendored)
- `thirdparty/cmsis_device_f1-v4.3.5.zip`: ST STM32F1 device headers (vendored)
- `thirdparty/STM32F1xx_CMSIS`: extracted locally from the vendored zips
  (gitignored; see the CI workflow)
- `thirdparty/rt-thread`: RT-Thread 5.3.0 source (local clone / `RTT_ROOT`,
  shared by `boards/gd32f503_pmic` and `boards/stm32f103_pmic`)
