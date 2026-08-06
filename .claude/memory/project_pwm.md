---
name: project_pwm
description: PWM/BMS project active state và current work
metadata:
  type: project
---

## Project Overview

BMS (Battery Management System) cho pin lithium 8 cell, điều khiển cân bằng bằng phase-shifted PWM.

**Hardware stack:**
- MCU chính: STM32F103CBT6
- Gateway/OTA: ESP32-C3
- Display: DWIN DGUS II T5L (480x272)
- Balancing: 8 kênh (BAL_CH1-BAL_CH8), PWM 100kHz, 25% duty (hardcoded trong `app_main.c`)

## Active Work (2026-06-30)

Người dùng đang tiến hành thiết lập bộ CLAUDE.md và memory files cho dự án PWM. Mục tiêu: cho Claude hiểu tổng quan dự án, conventions, và context để hỗ trợ tốt hơn.

Các file đã được tạo:
- `CLAUDE.md` — tổng quan, cấu trúc, safety rules, build commands
- `.claude/memory/MEMORY.md` + các memory files

## Architecture Notes

- **ESP32 Gateway** hoạt động như bridge: WiFi/MQTT ↔ STM32 UART
- **STM32 OTA** qua ESP32 dùng YMODEM protocol: ESP32 gửi firmware qua UART1 đến STM32 bootloader
- **Cloud OTA** cho ESP32: check GitHub Release manifest → download → flash
- **DWIN** giao tiếp UART 115200 N81, VP map 0x1000-0x2020

## Key Entry Points

- ESP32: `ESP32_Gateway/main/main.c` → `gateway_app_init()`
- STM32 App: `PWM/User/App/app_main.c`
- STM32 Bootloader: `bootloader_f1/` (target `bms_bootloader`)