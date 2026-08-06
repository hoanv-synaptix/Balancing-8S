---
name: ref_dwin
description: DWIN DGUS II display protocol reference
metadata:
  type: reference
---

## Hardware

Model: DMG48270C043_15WTR (4.3 inch, 480x272)
IC: T5L0 ASIC, DGUS II HMI
Flash UI: 8MB NOR Flash
Communication: UART2 RS232, 115200 bps, N81 (default)
**Cảnh báo:** MCU TTL UART cần RS232 transceiver, không đấu trực tiếp vào UART2 RS232.

## VP Memory Map

| Nhóm | VP Range | Content | Scale |
|------|----------|---------|-------|
| Overview | `0x1000-0x100F` | Voltage diff, balance current, max V/T | x100/x10 |
| Voltage | `0x1101-0x1108` | 8 cell voltages | x100 (1265→12.65V) |
| Temperature | `0x1201-0x1208` | 8 cell temperatures | x10 (330→33.0°C) |
| Resistance | `0x1301-0x1308` | 8 cell resistances | x10 (114→11.4mΩ) |
| Settings | `0x2000-0x2020` | Balance current, thresholds | various |

## Protocol

MCU→DWIN (write VP): `5A A5 [len] 82 [VP_H] [VP_L] [data...]`
DWIN→MCU (read VP): `5A A5 [len] 83 [VP_H] [VP_L] [data...]`

**Quy tắc:** Tất cả giá trị động dùng `uint16_t`. Gửi theo nhóm VP liên tiếp để giảm số frame.

## Reference

Tài liệu gốc: `C:\Users\bongd\Downloads\DMG48270C043_15WTR_Datasheet.pdf`
VP map: `D:\Projects\PWM\UI\dwin-vp-map.md`