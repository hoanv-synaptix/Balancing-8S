# PWM BMS - Tài liệu Dự án

> **Solution Architect View** | Được tạo: 2026-07-01

## Giới thiệu

Đây là bộ tài liệu kỹ thuật cho hệ thống **Battery Management System (BMS)** dùng để quản lý và cân bằng pin lithium 8 cell với điều khiển phase-shifted PWM.

### 2 Loại tài liệu

| Loại | Mục đích | Đối tượng |
|------|----------|------------|
| **High-Level Overview** | Hiểu tổng quan HW/FW, system flow | Tất cả mọi người |
| **Detail Documents** | Chi tiết implementation, specifications | Developer, Hardware Engineer |

## Cấu trúc tài liệu

### High-Level Overview
Dành cho tất cả mọi người - từ hardware engineer đến software developer, product owner.

| Tài liệu | Mô tả |
|----------|--------|
| [01-overview](01-high-level/overview.md) | Tổng quan dự án, mục tiêu, scope |
| [02-system-architecture](01-high-level/system-architecture.md) | Sơ đồ kiến trúc hệ thống với Mermaid diagrams |
| [03-hw-overview](01-high-level/hw-overview.md) | Tổng quan hardware - các thành phần và kết nối |
| [04-fw-overview](01-high-level/fw-overview.md) | Tổng quan firmware - các module và data flow |

### Core: Cân bằng Pin (Balancing)
**Đây là phần quan trọng nhất** của hệ thống - yêu cầu đọc kỹ trước khi động đến code.

| Tài liệu | Mô tả |
|----------|--------|
| [01-balancing-overview](02-balancing/balancing-overview.md) | Giới thiệu về cân bằng pin - tại sao cần, nguyên lý |
| [02-balancing-hardware](02-balancing/balancing-hardware.md) | Chi tiết hardware: 74HC595, MOSFET, mạch cân bằng |
| [03-balancing-sequence](02-balancing/balancing-sequence.md) | **CRITICAL:** Sequence chọn cell ODD/EVEN - tuân thủ bắt buộc |
| [04-balancing-software](02-balancing/balancing-software.md) | Implementation firmware cho balancing |

### Hardware Detail
Chi tiết kỹ thuật phần cứng.

| Tài liệu | Mô tả |
|----------|--------|
| [01-mcu-pinout](03-hardware/mcu-pinout.md) | STM32F103CBT6 - phân bổ chân I/O |
| [02-power-tree](03-hardware/power-tree.md) | Power architecture - các nguồn cấp |
| [03-adc-configuration](03-hardware/adc-configuration.md) | Cấu hình ADC - timing, sample rate |
| [04-pwm-configuration](03-hardware/pwm-configuration.md) | Cấu hình PWM - DCDC, Boost |

### Firmware Detail
Chi tiết kiến trúc firmware.

| Tài liệu | Mô tả |
|----------|--------|
| [01-esp32-gateway](04-firmware/esp32-gateway.md) | ESP32-C3 Gateway architecture |
| [02-stm32-architecture](04-firmware/stm32-architecture.md) | STM32F103 application architecture |
| [03-bootloader](04-firmware/bootloader.md) | Bootloader - yêu cầu và constraints |
| [04-communication](04-firmware/communication.md) | UART, SPI, RS485 communication |
| [firmware-main-flow](03-firmware/firmware-main-flow.md) | **Main firmware flow** - Source of truth cho implementation (EXCEL → DOCS → CODE) |

### Interfaces
Giao tiếp giữa các thành phần.

| Tài liệu | Mô tả |
|----------|--------|
| [01-hmi-interface](05-interfaces/hmi-interface.md) | DWIN HMI - protocol và VP map |
| [02-cloud-ota](05-interfaces/cloud-ota.md) | OTA flow - ESP32 và STM32 |
| [03-debug-interface](05-interfaces/debug-interface.md) | Debug interface |

### Safety
Các rules về safety - **bắt buộc tuân thủ**.

| Tài liệu | Mô tả |
|----------|--------|
| [01-safety-rules](06-safety/safety-rules.md) | Safety critical requirements |
| [02-fail-safe](06-safety/fail-safe.md) | Fail-safe behaviors |

## Glossary
Tham khảo [glossary.md](glossary.md) cho các thuật ngữ.

## Quick Links cho Developer

- [CLAUDE.md](../CLAUDE.md) - Developer quick reference
- [Build Commands](../CLAUDE.md#build-commands) - Cách build firmware
- [Safety Rules](../CLAUDE.md#safety-rules) - Safety requirements

---

*Document version: 1.0*
*Last updated: 2026-07-01*
