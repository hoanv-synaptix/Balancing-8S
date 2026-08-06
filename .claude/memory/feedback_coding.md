---
name: feedback_coding
description: Coding style và process preferences cho user
metadata:
  type: feedback
---

## Quy tắc đã xác lập

### Bootloader safety
**Bootloader phải giữ tất cả transistor cân bằng OFF.** Hardware phải bias gate signals về inactive khi STM32 reset. Đây là nguyên tắc bắt buộc, không có ngoại lệ. Vi phạm có thể gây hư hỏng phần cứng hoặc cháy nổ.

**Why:** Đây là hệ thống BMS với 8 cell lithium — transistor cân bằng bật nhầm khi boot = nguy hiểm.
**How to apply:** Mọi code liên quan đến bootloader, GPIO init, hoặc bất kỳ thay đổi nào về balancing control.

### Bootloader chỉ dùng HAL
Chỉ dùng STM32 HAL cho: RCC, GPIO, UART, FLASH, CRC, IWDG. Không enable balancing PWM, gate-driver, ADC control loop, hoặc DWIN UI behavior trong bootloader.

### Build artifact cho bootloader
Bootloader artifact chính thức là `bms_bootloader` target với linker script `STM32F103CBTX_BOOT.ld`. Không dùng CubeMX skeleton preset (chỉ dùng để check pinout thôi).

### CubeMX pin labels bắt buộc
Khi dùng CubeMX, labels phải khớp: `BAL_CH1`-`BAL_CH8`, optional `BAL_GATE_EN`. Thiếu labels = build fail.

### Git workflow
Commit format: `type(scope): message` (feat, fix, refactor, docs, etc.)