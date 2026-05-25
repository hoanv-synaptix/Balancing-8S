# STM32 Bootloader

The bootloader must keep every balancing transistor inactive. Hardware must
bias every gate-control signal to the inactive state while STM32 pins are
reset/high-Z.

The bootloader may use HAL for RCC, GPIO, UART, FLASH, CRC, and IWDG only. It
must not enable balancing PWM, gate-driver supplies, ADC-triggered control
loops, or DWIN UI behavior.

## CubeMX Pin Contract

The bootloader CubeMX project lives at `firmware/stm32/bootloader/Bootloader`.
CubeMX must generate `Bootloader/Core/Inc/main.h` with these exact GPIO labels:

- `BAL_CH1`
- `BAL_CH2`
- `BAL_CH3`
- `BAL_CH4`
- `BAL_CH5`
- `BAL_CH6`
- `BAL_CH7`
- `BAL_CH8`

The generated header must therefore expose `BAL_CHx_GPIO_Port` and `BAL_CHx_Pin`
for every channel. Missing labels must fail the CMake preflight/build. Do not
invent a fake pinout in docs or code.

If the hardware includes a global gate-driver enable, label it `BAL_GATE_EN`
and add it to `boot_safety.c` with the inactive level from the schematic before
enabling OTA on hardware.

Call `boot_safety_force_outputs_off()` immediately after `MX_GPIO_Init()` and
before UART/protocol work.

Build from VS Code/CMake using STM32CubeCLT. The bootloader CMake source root
is `firmware/stm32/bootloader`; generated CubeMX files stay under
`firmware/stm32/bootloader/Bootloader`.

## Build Path

Use the outer CMake project for product firmware:

```powershell
cmake --preset Debug
cmake --build --preset Debug
```

from `firmware/stm32/bootloader`.

The generated CubeMX preset under `firmware/stm32/bootloader/Bootloader` is
only a skeleton sanity check. It links against the generated 128KB flash script,
so it must not be used as the OTA bootloader release artifact.

The repo-owned product target is `bms_bootloader`. It links with
`STM32F103CBTX_BOOT.ld`, emits `.elf/.bin/.hex`, and enforces the 16KB
bootloader budget.
