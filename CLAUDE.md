# PWM BMS - Developer Quick Reference

> **ĐÂY LÀ FILE THAM CHIẾU NHANH CHO DEVELOPER**
> **Tài liệu đầy đủ: xem [docs/README.md](docs/README.md)**

---

## ⚠️ SAFETY RULES - BẮT BUỘC TUÂN THỦ

### Nguyên tắc bắt buộc

**1. Bootloader STM32 - Safety OFF on Boot:**
- Gọi `boot_safety_force_outputs_off()` ngay sau `MX_GPIO_Init()` và trước UART/protocol
- **CHỈ** dùng HAL cho: RCC, GPIO, UART, FLASH, CRC, IWDG
- **KHÔNG** bật balancing PWM, gate-driver, ADC control loop, hoặc DWIN UI behavior trong bootloader
- CubeMX pin labels bắt buộc: `BAL_CH1` - `BAL_CH8`, tùy chọn `BAL_GATE_EN`

**2. Bootloader Budget:**
- Artifact chính thức: `bms_bootloader` target (link với `STM32F103CBTX_BOOT.ld`)
- Giới hạn: **16KB flash**

**3. Hardware Bias:**
- Mạch phần cứng phải bias tất cả gate-control signals về **inactive state** khi STM32 pins ở reset/high-Z
- Tất cả MOSFET balancing ở **OFF** khi boot

**4. UART ESP32 ↔ STM32:**
- ESP32 UART1 hardcoded: TX=GPIO4, RX=GPIO5
- Kết nối với STM32 UART (115200 N81)

---

## Build Commands

### ESP32 Gateway
```powershell
cd ESP32_Gateway
idf.py build
idf.py -p COMX flash monitor     # flash + monitor
```

### STM32 App (PWM)
```powershell
cd PWM_stm32f103cbt6
cmake --preset Debug
cmake --build --preset Debug
```

### STM32 Bootloader
```powershell
cd bootloader_f1
cmake --preset Debug
cmake --build --preset Debug
# Output: bms_bootloader.elf/.bin/.hex
```

### CI Artifacts
- ESP32: `ESP32_Gateway/build/*.bin`, `bootloader.bin`, `partition-table.bin`
- STM32: `PWM_stm32f103cbt6/build/*.bin`, `*.hex`, `*.elf`

---

## Cấu trúc thư mục

```
D:\Projects\PWM\
├── PWM/                        # App STM32F1xx chính (CMake + Ninja)
├── PWM_stm32f103cbt6/          # Variant cho MCU F103CBT6 (CMake + Ninja)
├── bootloader_f1/              # Custom bootloader STM32F103 (16KB budget)
│   └── Bootloader/             # CubeMX skeleton (không dùng trực tiếp)
├── Bootloader/                 # Library bootloader ST (tham khảo/thư viện)
├── ESP32_Gateway/              # ESP32 firmware (ESP-IDF v5.1, CMake)
│   ├── components/
│   │   ├── gateway_app/        # Init: UART, WiFi, MQTT, Web, OTA
│   │   ├── gateway_wifi/       # WiFi station/AP mode
│   │   ├── gateway_mqtt/       # MQTT client (remote OTA trigger)
│   │   ├── gateway_web/        # Web server (mongoose, config UI)
│   │   ├── gateway_storage/    # NVS storage
│   │   ├── stm32_ota/          # YMODEM serial flash STM32
│   │   ├── ota_cloud/          # Cloud OTA: manifest check, download, SHA256
│   │   └── ymodem_sender/      # YMODEM protocol implementation
│   └── main/
├── UI/                         # DWIN HMI assets
│   ├── dwin-vp-map.md          # VP memory map (480x272)
│   └── DWIN_SET/               # DWIN configuration
├── tools/                       # Build & test tools
│   ├── ntc_test.py             # NTC unit test (Python, 23 cases)
│   └── make_ota_manifest.ps1   # OTA manifest generator
└── .github/workflows/          # CI/CD
    ├── esp32.yml               # ESP-IDF v5.1 build
    └── stm32.yml               # ARM GCC 10-2020-q4 build
```

---

## Key Technologies

| Component | Tech | Build |
|-----------|------|-------|
| STM32 Firmware | C, HAL, CMake, Ninja | STM32CubeCLT, ARM GCC 10-2020-q4 |
| ESP32 Gateway | C, ESP-IDF v5.1, CMake | ESP-IDF |
| Bootloader | C, SCons / CMake | SCons / CMake |
| Display | DWIN DGUS II T5L, UART 115200 | DGUS Tool (PC) |
| Web Server | Mongoose | ESP-IDF |
| OTA Protocol | YMODEM (serial), HTTPS+JSON (cloud) | Custom |
| CI/CD | GitHub Actions | Ubuntu |

---

## Code Conventions

- **Encoding:** UTF-8 (có BOM cho file config/text nếu cần Windows compatibility)
- **Naming:** snake_case cho C files/variables, CamelCase cho functions/types, SCREAMING_SNAKE_CASE cho macros/enums
- **HAL usage:** Chỉ dùng STM32 HAL, không bare-metal register access trong app code
- **ESP-IDF:** Dùng `ESP_ERROR_CHECK()` cho init errors, `ESP_LOGI/W/E` cho logging
- **DWIN:** Gửi theo nhóm VP để giảm số frame
- **Git:** Commit message format: `type(scope): message` (feat, fix, refactor, docs, etc.)

---

## Known Constraints

| Constraint | Value |
|------------|-------|
| Bootloader budget | **16KB** flash |
| ESP32 UART1 | TX=GPIO4, RX=GPIO5 |
| DWIN | UART2 RS232, 115200 N81 |
| Balancing channels | 8 (BAL_CH1-BAL_CH8) |
| PWM | Phase-shifted 100kHz, 25% duty (hardcoded) |

---

## OTA Flow Summary

1. ESP32 check `ota-manifest.json` theo configurable interval (default 1h)
2. Manifest schema: `ota-manifest-v1` với `version_code`, `version_label`, `firmware_url`, `firmware_size`, `firmware_sha256`
3. Download firmware vào SPIFFS, verify SHA256
4. STM32 bootloader reset → gửi `0x55` → chờ `'C'` (YMODEM start)
5. ESP32 gửi firmware qua YMODEM qua UART1
6. STM32 bootloader flash, verify checksum

### OTA Manifest Tool
```powershell
.\tools\make_ota_manifest.ps1 -Firmware .\build\ESP32_Gateway.bin -VersionCode 1002003 -VersionLabel 1.2.3 -FirmwareUrl https://github.com/... -ReleaseTag v1.2.3 -OutFile .\build\ota-manifest.json
```

---

## Critical Documents

| Document | Path | Description |
|----------|------|-------------|
| **Balancing Sequence** | `docs/02-balancing/balancing-sequence.md` | **CRITICAL:** 74HC595 sequence - bắt buộc tuân thủ |
| Balancing Overview | `docs/02-balancing/balancing-overview.md` | Tổng quan cân bằng pin |
| System Architecture | `docs/01-high-level/system-architecture.md` | Sơ đồ kiến trúc |
| Safety Rules | `docs/06-safety/safety-rules.md` | Safety requirements đầy đủ |
| DWIN VP Map | `UI/dwin-vp-map.md` | VP memory map |

---

## Unit Testing

```powershell
# NTC module (23 test cases, all pass)
python tools/ntc_test.py
python tools/ntc_test.py --table   # reference table

# Pattern: Python replica of C formula → deterministic → CI-friendly
```

---



| Issue | Check |
|-------|-------|
| Balancing không hoạt động | Kiểm tra EN bit = 1 trong END state |
| MOSFET nóng bất thường | Verify sequence: IDLE → Step1 → Step2 → Step3 → Step4 → END |
| OTA fail | Kiểm tra UART connection ESP32 ↔ STM32 |
| HMI không hiển thị | Kiểm tra RS485 connection, baudrate 115200 |

---

*Last updated: 2026-07-01* (NTC refactor + unit test)
*Document type: Developer Quick Reference*
