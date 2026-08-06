# Codex Context — STM32F103CBT6 BLC Routing Test with 2-Digit 7-Segment 74HC595 Module

## 1. Objective

Build a reusable firmware implementation for the ACCU 8S active-balancing controller using an STM32F103CBT6.

The first milestone is **not** to control the real power stage. Instead, use a 2-digit 7-segment display module driven by two cascaded 74HC595 ICs as a visual simulator for the 16-bit BLC routing output.

The implementation must be structured so that the same BLC routing FSM can later drive the real balancing board with minimal or no algorithm changes.

## 2. Source Documents

Read these files before editing code:

- `/mnt/data/ACCU_8S_Solution_Architecture_v0.2.md`
- `/mnt/data/Block_Diagram.pdf`
- `/mnt/data/IO_define.pdf`
- `/mnt/data/MCU.pdf`
- `/mnt/data/TaiLieu.xlsx`

Treat `IO_define.pdf` and `MCU.pdf` as the primary references for BLC bit mapping, routing sequence, and STM32 pin assignments.

## 3. Confirmed System Context

### 3.1 MCU

- STM32F103CBT6
- HAL-based STM32CubeIDE project

### 3.2 Active-balancing topology

The confirmed balancing architecture is:

```text
Battery PACK -> DC/DC stage -> switch matrix -> selected cell
```

This is PACK-to-cell balancing, not direct cell-to-cell balancing.

### 3.3 BLC routing output

The real board uses two cascaded 74HC595 devices, represented as one logical 16-bit word.

Logical bit mapping:

```text
b15 = Cell0
b14 = Cell1
b13 = Cell2
b12 = Cell3
b11 = Cell4
b10 = Cell5
b9  = Cell6
b8  = Cell7
b7  = Cell8
b6  = Cell_L_EVEN
b5  = Cell_L_ODD
b4  = Cell_H_EVEN
b3  = Cell_H_ODD
b2  = EN
b1  = Reserved
b0  = Reserved
```

Reserved bits must always remain 0 in the logical BLC word.

### 3.4 Mandatory routing sequence

The sequence must always be:

```text
IDLE = 0x0000
-> enable LOW selector
-> wait 10 ms
-> enable required cell taps
-> wait 10 ms
-> enable HIGH selector
-> wait 10 ms
-> cell voltage may be sampled here
-> set EN
-> PWM may start only after EN is active
```

Shutdown sequence must be the reverse:

```text
PWM OFF
-> EN OFF
-> HIGH selector OFF
-> cell taps OFF
-> LOW selector OFF
-> IDLE = 0x0000
```

Never change the selected cell while PWM or EN is active.

Any illegal state must force a safe output.

### 3.5 Route rule currently inferred

The documents explicitly show:

```text
Cell 1 -> Cell0 + Cell1 + ODD selectors
Cell 2 -> Cell1 + Cell2 + EVEN selectors
```

For the test implementation, infer:

```text
target cell N uses Cell(N-1) and Cell(N)
odd target cell -> LOW_ODD and HIGH_ODD
even target cell -> LOW_EVEN and HIGH_EVEN
```

Valid target cells are 1..8.

Important: mark this rule as an assumption in code and documentation because the detailed power-stage schematic has not yet confirmed all cells 3..8.

## 4. STM32 Pin Mapping

Use the same pins as the real BLC board:

```text
PB3  = SPI1_SCK
PB5  = SPI1_MOSI
PA15 = HC595 latch / NSS controlled as GPIO
PB4  = HC595 nOE on the real board
PB6  = HC595 nMR on the real board
```

For the LED module, only DATA, CLOCK, LATCH, VCC, and GND may be exposed.

Initial LED-module connection:

```text
STM32 PB5  -> module DATA / SDI
STM32 PB3  -> module CLOCK / SCLK
STM32 PA15 -> module LATCH / LOAD
STM32 3.3V -> module VCC
STM32 GND  -> module GND
```

Use 3.3 V first.

## 5. LED Module Role

The LED display is not used to display decimal numbers.

Treat its 16 physical segments as 16 visual output indicators. Each logical BLC bit should cause one physical segment to change state.

The module may have:

- active-low segments
- reversed order of the two 74HC595 bytes
- non-obvious segment order

Therefore implement a hardware abstraction that supports:

```text
active_low      : bool
swap_bytes      : bool
optional 16-bit logical-to-physical remap
```

First run a walking-bit test to discover the actual mapping.

## 6. Required Firmware Architecture

Use separate modules. Do not put the whole implementation in `main.c`.

Recommended structure:

```text
Core/Inc/hc595.h
Core/Src/hc595.c
Core/Inc/blc_bits.h
Core/Inc/blc_route.h
Core/Src/blc_route.c
Core/Inc/blc_test.h
Core/Src/blc_test.c
```

Optional later modules:

```text
power_stage.h/.c
fault_manager.h/.c
cell_measurement.h/.c
```

## 7. HC595 Driver Requirements

Implement a generic 16-bit HC595 driver.

Suggested API:

```c
typedef struct
{
    SPI_HandleTypeDef *hspi;
    GPIO_TypeDef *latch_port;
    uint16_t latch_pin;
    bool active_low;
    bool swap_bytes;
    const uint8_t *logical_to_physical_map; // optional
} HC595_HandleTypeDef;

HAL_StatusTypeDef HC595_Init(HC595_HandleTypeDef *dev);
HAL_StatusTypeDef HC595_WriteLogical16(HC595_HandleTypeDef *dev,
                                       uint16_t logical_value);
HAL_StatusTypeDef HC595_WritePhysical16(HC595_HandleTypeDef *dev,
                                        uint16_t physical_value);
```

Driver behavior:

1. Validate pointers.
2. Convert logical bits to physical bits if a map is configured.
3. Apply active-low inversion if configured.
4. Apply byte swap if configured.
5. Pull latch low.
6. Transmit exactly two bytes using `HAL_SPI_Transmit`.
7. Pulse latch high then low.
8. Return HAL status.

Keep a software shadow of the last logical and physical value for debugging.

## 8. BLC Routing FSM Requirements

The FSM must be non-blocking. Do not use `HAL_Delay()` in the production routing FSM.

Use `HAL_GetTick()` or an injected timestamp.

Suggested states:

```text
IDLE
SET_LOW
WAIT_LOW
SET_CELL
WAIT_CELL
SET_HIGH
WAIT_HIGH
SET_ENABLE
BALANCING
CLEAR_ENABLE
WAIT_ENABLE_OFF
CLEAR_HIGH
WAIT_HIGH_OFF
CLEAR_CELL
WAIT_CELL_OFF
CLEAR_LOW
COMPLETE
FAULT
```

Suggested API:

```c
typedef enum
{
    BLC_OK = 0,
    BLC_BUSY,
    BLC_INVALID_ARGUMENT,
    BLC_INVALID_CELL,
    BLC_DRIVER_ERROR,
    BLC_ILLEGAL_STATE
} BLC_Result_t;

BLC_Result_t BLC_Init(BLC_HandleTypeDef *ctx,
                      HC595_HandleTypeDef *driver,
                      uint32_t step_delay_ms);

BLC_Result_t BLC_Start(BLC_HandleTypeDef *ctx,
                       uint8_t target_cell);

void BLC_Process(BLC_HandleTypeDef *ctx,
                 uint32_t now_ms);

BLC_Result_t BLC_RequestStop(BLC_HandleTypeDef *ctx);

void BLC_ForceSafeState(BLC_HandleTypeDef *ctx);

bool BLC_IsIdle(const BLC_HandleTypeDef *ctx);
bool BLC_IsReadyForPwm(const BLC_HandleTypeDef *ctx);
bool BLC_IsBalancing(const BLC_HandleTypeDef *ctx);
```

### 8.1 Safety invariants

Validate these invariants before every HC595 write:

- reserved bits are zero
- not both LOW_ODD and LOW_EVEN
- not both HIGH_ODD and HIGH_EVEN
- EN may only be set when LOW, CELL, and matching HIGH are already set
- selected cell mask must contain exactly two adjacent tap bits
- selector parity must match the target cell
- no route changes while EN is set

If validation fails:

```text
write logical 0x0000
set FAULT
store fault reason
```

### 8.2 Timing

Two configurations are required:

```text
Visual test mode: 500-1000 ms per routing step
Real hardware mode: 10 ms per routing step
```

The delay must be a runtime or compile-time configuration, not duplicated FSM logic.

## 9. Test Application Requirements

Implement a test sequencer that automatically runs cells 1 through 8.

Flow:

```text
start Cell 1
-> execute routing sequence visibly
-> hold EN state for 2 seconds
-> request stop
-> execute reverse shutdown visibly
-> wait 1 second in IDLE
-> start Cell 2
...
-> repeat through Cell 8
```

Do not modify the BLC FSM for display testing. Only configure longer delays.

Suggested APIs:

```c
void BLC_Test_Init(BLC_TestContext_t *test,
                   BLC_HandleTypeDef *blc);

void BLC_Test_Process(BLC_TestContext_t *test,
                      uint32_t now_ms);
```

## 10. Walking-Bit Calibration Test

Before running the BLC FSM, implement a temporary calibration mode:

```text
logical b0 on for 700 ms
logical b1 on for 700 ms
...
logical b15 on for 700 ms
all off
```

Record the physical segment activated by each logical bit.

Expected configurable outcomes:

- if all segments are inverted, set `active_low = true`
- if left and right displays are swapped, set `swap_bytes = true`
- if bit order is arbitrary, fill a 16-entry mapping table

Suggested mapping representation:

```c
static const uint8_t blc_to_led_bit[16] =
{
    0, 1, 2, 3, 4, 5, 6, 7,
    8, 9, 10, 11, 12, 13, 14, 15
};
```

Each entry gives the physical output bit used by that logical BLC bit.

## 11. Main Integration

Keep `main.c` small.

Expected pattern:

```c
int main(void)
{
    HAL_Init();
    SystemClock_Config();
    MX_GPIO_Init();
    MX_SPI1_Init();

    App_Init();

    while (1)
    {
        const uint32_t now = HAL_GetTick();
        App_Process(now);
    }
}
```

`App_Process()` should call:

```text
BLC_Process()
BLC_Test_Process()
```

## 12. CubeMX Configuration Notes

Configure SPI1 as:

```text
Master
Transmit-only or full duplex master
8-bit data size
MSB first
CPOL low
CPHA first edge
software NSS
slow prescaler initially, e.g. 32 or 64
```

Configure PA15 as a normal GPIO output for latch.

Be aware that PA15, PB3, and PB4 are JTAG pins after reset on STM32F103. Disable JTAG while keeping SWD enabled:

```text
SYS -> Debug = Serial Wire
```

Otherwise PA15/PB3/PB4 may not operate as expected.

This is a critical bring-up detail.

## 13. Logging

Add optional UART debug logging behind a compile-time macro:

```c
#define BLC_ENABLE_LOG 1
```

Useful log format:

```text
[BLC] target=1 state=SET_LOW logical=0x0020
[BLC] target=1 state=SET_CELL logical=0xC020
[BLC] target=1 state=SET_HIGH logical=0xC028
[BLC] target=1 state=SET_ENABLE logical=0xC02C
[BLC] target=1 state=CLEAR_ENABLE logical=0xC028
[BLC] target=1 state=IDLE logical=0x0000
```

Do not make logging mandatory for FSM operation.

## 14. Development Plan

### Phase 1 — Inspect project

1. Identify whether an STM32CubeIDE project already exists.
2. Locate generated SPI1 and GPIO initialization.
3. Confirm HAL library usage and compiler settings.
4. Confirm PA15/PB3/PB5 are available.
5. Ensure JTAG is disabled and SWD remains enabled.
6. Do not change unrelated peripherals.

Deliverable:

- short project assessment
- list of files to create or modify

### Phase 2 — HC595 driver

1. Create `hc595.h/.c`.
2. Implement 16-bit SPI transmission.
3. Implement latch pulse.
4. Add active-low option.
5. Add byte-swap option.
6. Add optional bit-remapping table.
7. Add last-value shadow variables.
8. Handle SPI errors.

Acceptance tests:

- `0x0000`
- `0xFFFF`
- `0xAAAA`
- `0x5555`
- walking bit b0..b15

### Phase 3 — BLC definitions and route builder

1. Create `blc_bits.h`.
2. Define all 16 logical bits.
3. Implement target-cell route generation.
4. Validate target range 1..8.
5. Validate adjacent tap mask.
6. Validate odd/even selector pairing.
7. Clearly comment the inferred routing assumption.

Acceptance tests:

```text
Cell1 -> taps Cell0|Cell1, LOW_ODD, HIGH_ODD
Cell2 -> taps Cell1|Cell2, LOW_EVEN, HIGH_EVEN
Cell8 -> taps Cell7|Cell8, LOW_EVEN, HIGH_EVEN
invalid cell 0 and 9 rejected
```

### Phase 4 — Non-blocking BLC FSM

1. Create `blc_route.h/.c`.
2. Implement state transitions.
3. Implement elapsed-time checks robust to tick wraparound.
4. Validate output before every write.
5. Implement controlled stop sequence.
6. Implement safe-state handling.
7. Expose `BLC_IsReadyForPwm()` only after EN is committed.
8. Store last fault reason.

Acceptance tests:

- exact forward output order
- exact reverse output order
- no EN before three wait phases complete
- start rejected while busy
- invalid cell rejected
- SPI failure forces FAULT and logical zero
- stop request from BALANCING performs reverse shutdown

### Phase 5 — Visual test sequencer

1. Create `blc_test.h/.c`.
2. Cycle target cells 1..8.
3. Hold balancing state for 2 seconds.
4. Use 700 ms routing delay in visual mode.
5. Pause in IDLE before next cell.
6. Repeat continuously.

Acceptance test:

- user can visually distinguish each step on the two 7-segment displays

### Phase 6 — Integration

1. Add initialization to application layer.
2. Call FSM and test sequencer from main loop.
3. Keep generated CubeMX sections intact.
4. Avoid editing generated code outside USER CODE sections unless creating standalone modules.
5. Build with zero errors and preferably zero warnings.

### Phase 7 — Real-board readiness

1. Add compile-time profile:

```c
#define BLC_PROFILE_LED_TEST 1
```

2. LED test profile:

```text
step delay = 700 ms
active-low/remap enabled as required
PWM calls disabled
```

3. Real board profile:

```text
step delay = 10 ms
direct logical output mapping
PB4 nOE controlled
PB6 nMR controlled
Power Stage FSM integrated
```

4. Ensure PWM start is impossible until `BLC_IsReadyForPwm()` is true.
5. Ensure PWM stop precedes `BLC_RequestStop()`.

## 15. Required Deliverables from Codex

Before coding, output:

1. Summary of understanding.
2. Files found in the project.
3. Files planned for creation/modification.
4. Assumptions and unresolved questions.
5. Detailed implementation sequence.

Then implement in small reviewable steps.

After coding, output:

1. Changed-file list.
2. Explanation of each module.
3. CubeMX settings required.
4. Wiring table.
5. Build result.
6. Test procedure.
7. Expected LED sequence for Cell 1 and Cell 2.
8. Known limitations.

## 16. Expected Logical Patterns

For target Cell 1:

```text
IDLE        = 0x0000
LOW_ODD     = 0x0020
CELL taps   = 0xC020
HIGH_ODD    = 0xC028
ENABLE      = 0xC02C
```

Reverse:

```text
EN off      = 0xC028
HIGH off    = 0xC020
CELL off    = 0x0020
LOW off     = 0x0000
```

For target Cell 2:

```text
IDLE        = 0x0000
LOW_EVEN    = 0x0040
CELL taps   = 0x6040
HIGH_EVEN   = 0x6050
ENABLE      = 0x6054
```

Reverse:

```text
EN off      = 0x6050
HIGH off    = 0x6040
CELL off    = 0x0040
LOW off     = 0x0000
```

These values are logical BLC values before active-low inversion, byte swapping, or LED-specific remapping.

## 17. Constraints

- Do not implement PWM power control in this milestone.
- Do not use blocking delays inside the production BLC FSM.
- Do not change the BLC logical mapping to match the display wiring.
- Keep display-specific conversion inside the HC595/output adapter.
- Do not allow reserved bits to become 1.
- Do not start a new route while the current route is active.
- Do not silently recover from an illegal routing state; enter FAULT and force safe output.
- Keep all code compatible with STM32F1 HAL and typical CubeIDE C settings.

## 18. Initial Questions Codex Should Resolve from the Repository

1. Is SPI1 already configured on PB3/PB5?
2. Is PA15 currently assigned as GPIO output?
3. Is Serial Wire debug enabled instead of full JTAG?
4. Which UART, if any, is available for debug logging?
5. Does the project use C99, GNU11, or another C standard?
6. Are custom application folders already present?
7. Is there an existing scheduler or tick task framework?
8. Is the module active-low and what is its byte/segment order?

Do not block implementation on question 8. Implement configurability and provide a walking-bit calibration mode.
