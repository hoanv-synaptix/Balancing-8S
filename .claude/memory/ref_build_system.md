---
name: ref_build_system
description: Build commands và toolchain reference
metadata:
  type: reference
---

## ESP32 Gateway

```powershell
cd ESP32_Gateway
idf.py build                    # build
idf.py -p COMX flash monitor    # flash + serial monitor
```

Toolchain: ESP-IDF v5.1
Output: `build/ESP32_Gateway.bin`, `build/bootloader/bootloader.bin`, `build/partition_table/partition-table.bin`

## STM32 App (PWM_stm32f103cbt6)

```powershell
cd PWM_stm32f103cbt6
cmake --preset Debug
cmake --build --preset Debug
```

Toolchain: ARM GCC 10-2020-q4, CMake + Ninja
Output: `build/*.bin`, `*.hex`, `*.elf`

## STM32 Bootloader (bootloader_f1)

```powershell
cd bootloader_f1
cmake --preset Debug
cmake --build --preset Debug
```

Target: `bms_bootloader`
Linker: `STM32F103CBTX_BOOT.ld` (16KB budget)
**Không dùng** CubeMX skeleton preset

## CI/CD

- ESP32: `.github/workflows/esp32.yml` — espressif/esp-idf-ci-action@v1, ESP-IDF v5.1
- STM32: `.github/workflows/stm32.yml` — ARM GCC 10-2020-q4, CMake + Ninja

## OTA Manifest Tool

```powershell
.\tools\make_ota_manifest.ps1 -Firmware .\build\ESP32_Gateway.bin -VersionCode 1002003 -VersionLabel 1.2.3 -FirmwareUrl https://github.com/... -ReleaseTag v1.2.3 -OutFile .\build\ota-manifest.json
```