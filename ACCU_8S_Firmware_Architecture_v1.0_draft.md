# ACCU 8S Active Balancing System
## Firmware Software Architecture Document

**Document ID:** ACCU8S-FW-SAD  
**Version:** 1.0-draft  
**Target MCU:** STM32F103CBT6  
**System topology:** 8-series battery pack, pack-to-cell active balancing  
**Execution model:** Cooperative event-driven firmware, no RTOS in the initial release  
**Status:** Architecture baseline for review

---

## 1. Purpose

This document defines the firmware architecture for the ACCU 8S active balancing controller.

The document establishes:

- software layers and allowed dependencies;
- module ownership of hardware and business logic;
- event-driven execution model;
- scheduling and timing model;
- fault-handling authority;
- mandatory safe-state behavior;
- measurement and balancing data flow;
- FCT integration;
- logging and diagnostics;
- static-memory policy;
- folder structure and public API rules;
- rules that allow future CI/CD and release qualification.

This document is a design baseline. Values that depend on hardware characterization or control-loop tuning are marked **TBD** and shall be implemented as centralized configuration values rather than scattered constants.

---

## 2. Confirmed Product Scope

### 2.1 Hardware target

```text
MCU: STM32F103CBT6
Pack: 8 cells in series
Balancing direction: Pack → selected cell
Cell-selection network: 2 × 74HC595
External temperature channels: 8 × NTC via SN74LV4051
On-board temperature: 1 × NTC
Communication: RS485, debug UART, wireless module interface
External memory: SPI Flash
```

### 2.2 Model scope

The PLECS model `Pack2Cell_Push_Pull.plecs` is treated as a control and power-stage prototype.

Some parts of that model use four cells. Product firmware shall be designed for exactly eight cells, while keeping the cell count centralized as a compile-time configuration constant.

```c
#define ACCU_CELL_COUNT    (8U)
```

### 2.3 Energy-flow scope

The first product release supports:

```text
8S pack / intermediate bus
            ↓
       selected cell
```

The following flow is outside the current product scope:

```text
high cell → intermediate storage → low cell
```

The architecture shall not assume a source-cell selection algorithm.

---

## 3. Architectural Goals

The firmware shall:

1. enter a hardware-safe state immediately after reset;
2. keep application and business modules independent of STM32 HAL/LL;
3. use one set of production drivers for both normal firmware and FCT;
4. prevent application code from directly manipulating HC595 routing;
5. separate balancing decisions, energy-transfer control and physical routing;
6. allow high-priority faults to stop power conversion immediately;
7. avoid dynamic memory allocation;
8. avoid blocking waits in normal runtime;
9. support deterministic automated tests and CI/CD release gates;
10. allow replacement of the cooperative kernel by an RTOS later without rewriting business logic.

---

## 4. Key Architecture Decisions

| ADR | Decision |
|---|---|
| ADR-001 | Use cooperative event-driven execution with state machines and a super loop. |
| ADR-002 | Do not use an RTOS in the initial product release. |
| ADR-003 | Application and business modules shall not call HAL, LL or CMSIS peripheral APIs directly. |
| ADR-004 | FCT and normal application shall use the same production drivers and services. |
| ADR-005 | Fault Manager has the highest software authority. |
| ADR-006 | Safe Manager is a dedicated module. |
| ADR-007 | Application shall control balancing through high-level APIs, not raw HC595 writes. |
| ADR-008 | ADC driver returns raw samples; engineering-unit conversion belongs to measurement services. |
| ADR-009 | Dynamic allocation (`malloc`, `free`, heap-owned objects) is prohibited. |
| ADR-010 | Logging uses a structured logging framework with levels and selectable backends. |
| ADR-011 | Balance Supervisor, Energy Transfer Controller and BLC Routing Manager are separate modules. |
| ADR-012 | Critical shutdown shall not depend solely on the event queue. |
| ADR-013 | Control-loop and PWM timing values are centralized configuration parameters. |

---

## 5. System Context

```text
                    ┌──────────────────────┐
                    │ 8S Battery Pack      │
                    └──────────┬───────────┘
                               │
                   voltage / temperature
                               │
                    ┌──────────▼───────────┐
                    │ Measurement Front End │
                    └──────────┬───────────┘
                               │ raw ADC
                    ┌──────────▼───────────┐
                    │ STM32F103CBT6        │
                    │                      │
Commands / status ◄─┤ RS485 / Wireless    │
                    │                      │
                    │ Event-driven FW      │
                    └──────────┬───────────┘
                               │
                     routing + PWM control
                               │
                    ┌──────────▼───────────┐
                    │ Pack-to-Cell DCDC    │
                    └──────────┬───────────┘
                               │
                         selected cell
```

---

## 6. Software Layer Model

```text
┌──────────────────────────────────────────────────────────┐
│ Application Modes                                        │
│ Normal Application | Engineering | Factory Test          │
├──────────────────────────────────────────────────────────┤
│ Business / Supervisory Layer                             │
│ System Manager | Balance Supervisor | Fault Manager      │
├──────────────────────────────────────────────────────────┤
│ Service Layer                                             │
│ Measurement | Energy Transfer | BLC Routing | Comm       │
│ Logging | Diagnostics | Configuration | Safe Manager     │
├──────────────────────────────────────────────────────────┤
│ Device Driver Layer                                       │
│ ADC | PWM | HC595 | MUX | Flash | UART | RS485 | GPIO    │
├──────────────────────────────────────────────────────────┤
│ Platform Layer                                            │
│ STM32 HAL/LL/CMSIS | startup | linker | board init       │
├──────────────────────────────────────────────────────────┤
│ Hardware                                                  │
└──────────────────────────────────────────────────────────┘
```

### 6.1 Dependency rule

A module may depend only on modules in the same layer or a lower layer, subject to an explicit public interface.

Forbidden examples:

```text
Balance Supervisor → HAL_TIM
FCT Test Case      → HAL_GPIO
Communication      → raw HC595 driver
ADC Driver         → Balance Supervisor
```

Allowed examples:

```text
Balance Supervisor → EnergyTransfer API
FCT Test Case      → BLC Routing API
Measurement Service → ADC Driver
Safe Manager       → PWM / Routing / Relay service APIs
```

---

## 7. Execution Model

### 7.1 Cooperative event-driven kernel

The runtime consists of:

- interrupt and DMA producers;
- fixed-size event queue;
- event dispatcher;
- cooperative scheduler;
- non-blocking state machines;
- hardware timers for hard real-time activities.

```c
int main(void)
{
    Platform_EarlySafeInit();
    Platform_Init();
    System_Init();

    for (;;)
    {
        Event_t event;

        while (EventQueue_TryGet(&event))
        {
            EventDispatcher_Dispatch(&event);
        }

        Scheduler_RunPending();
        FaultManager_ProcessPending();
        Log_Process();
        Watchdog_Service();
        Platform_Idle();
    }
}
```

### 7.2 Prohibited runtime behavior

Normal runtime modules shall not use:

```c
HAL_Delay(...);
while (peripheral_busy) { }
while (condition_not_met) { }
malloc(...);
free(...);
```

A short bounded hardware wait may exist only in a low-level driver when required by hardware startup, and must be documented with a timeout.

### 7.3 Interrupt rules

Interrupt service routines shall:

- clear the interrupt source;
- capture minimal status;
- perform immediate hardware shutdown when required;
- publish a compact event;
- return quickly.

Interrupt service routines shall not:

- format logs;
- perform unit conversion;
- run the balancing algorithm;
- parse communication protocols;
- perform long SPI transactions;
- wait for another interrupt.

---

## 8. Timing Architecture

### 8.1 Timing domains

The firmware uses four timing domains.

| Domain | Mechanism | Typical function |
|---|---|---|
| Switching | Hardware timer | PWM_A, PWM_B, charge-pump PWM |
| Fast control | Timer-triggered ISR / synchronized update | current control and duty update |
| Acquisition | Timer trigger + ADC/DMA | voltage/current sampling |
| Supervisory | Events + scheduler | balancing decision, NTC scan, communication, logging |

### 8.2 Configurable timing parameters

The exact frequencies are not yet fixed. They shall be defined centrally.

```c
typedef struct
{
    uint32_t pwm_frequency_hz;
    uint32_t current_loop_frequency_hz;
    uint32_t voltage_loop_frequency_hz;
    uint32_t measurement_publish_frequency_hz;
    uint32_t supervisor_period_ms;
    uint32_t ntc_scan_period_ms;
    uint32_t communication_period_ms;
} TimingConfig_t;
```

Initial values shall remain **TBD** until validated against:

- power-stage topology;
- transformer and MOSFET characteristics;
- ADC acquisition time;
- PLECS control model;
- CPU load;
- required current-loop bandwidth;
- measurement noise;
- thermal behavior.

### 8.3 Frequency relationship rules

The architecture shall enforce logical relationships, even before exact numbers are selected.

```text
PWM frequency
    > current-control frequency
    >= ADC current-sampling frequency
    > voltage-control frequency
    > balancing-supervisor frequency
```

Recommended implementation pattern:

```text
PWM timer period
    └─ synchronous ADC trigger
          └─ DMA/raw sample buffer
                └─ fast current-control update
                      └─ decimation
                            └─ voltage loop
                                  └─ measurement-ready event
```

### 8.4 Timing configuration policy

Timing values shall not be hard-coded inside algorithms.

Use:

```c
ControlConfig_Get()->current_loop_frequency_hz
```

Do not use:

```c
#define LOOP_TS 0.00002f
```

inside multiple unrelated source files.

---

## 9. Event Architecture

### 9.1 Event definition

```c
typedef enum
{
    EVT_NONE = 0,

    EVT_SYSTEM_STARTED,
    EVT_PERIODIC_TICK,

    EVT_ADC_BUFFER_READY,
    EVT_MEASUREMENT_SET_READY,
    EVT_MEASUREMENT_INVALID,

    EVT_BALANCE_EVALUATE,
    EVT_BALANCE_START_REQUEST,
    EVT_BALANCE_STOP_REQUEST,

    EVT_ROUTING_READY,
    EVT_ROUTING_STOPPED,
    EVT_TRANSFER_STARTED,
    EVT_TRANSFER_COMPLETED,

    EVT_FAST_FAULT_LATCHED,
    EVT_FAULT_CHANGED,
    EVT_SAFE_STATE_REACHED,

    EVT_COMM_FRAME_RECEIVED,
    EVT_FCT_COMMAND_RECEIVED,

    EVT_TIMEOUT
} EventId_t;
```

### 9.2 Static payload

```c
typedef struct
{
    EventId_t id;
    uint32_t timestamp_ms;

    union
    {
        struct {
            uint8_t buffer_index;
            uint16_t sequence;
        } adc;

        struct {
            uint16_t code;
            uint16_t detail;
        } fault;

        struct {
            uint16_t command_id;
            uint16_t argument;
        } command;

        struct {
            uint8_t target_cell;
        } balance;
    } data;
} Event_t;
```

### 9.3 Queue policy

- Queue storage is statically allocated.
- Queue capacity is compile-time configured.
- ISR and thread-context posting use separate APIs.
- Queue overflow is counted and reported.
- Critical shutdown never waits for successful queue insertion.
- Events shall carry identifiers or buffer indices, not pointers to short-lived stack objects.
- High-rate raw samples shall not be posted individually.
- The event queue is for notifications, not bulk data transfer.

---

## 10. Scheduler Architecture

The cooperative scheduler executes low-frequency tasks.

```c
typedef void (*ScheduledCallback_t)(uint32_t now_ms);

typedef struct
{
    ScheduledCallback_t callback;
    uint32_t period_ms;
    uint32_t next_release_ms;
    bool enabled;
} ScheduledTask_t;
```

Candidate scheduled functions:

| Task | Initial timing |
|---|---|
| Balance supervisory evaluation | TBD |
| External NTC scan | TBD |
| Communication heartbeat | TBD |
| Log flush | TBD |
| Diagnostic counters | TBD |
| Flash maintenance | On demand / low priority |

A scheduled callback must have a documented maximum execution time and may not block.

---

## 11. Module Architecture

## 11.1 System Manager

### Responsibilities

- initialize application services;
- own the top-level operating mode;
- coordinate startup;
- coordinate normal shutdown;
- publish mode changes;
- reject unavailable commands.

### Modes

```c
typedef enum
{
    SYSTEM_MODE_BOOT = 0,
    SYSTEM_MODE_NORMAL,
    SYSTEM_MODE_ENGINEERING,
    SYSTEM_MODE_FCT,
    SYSTEM_MODE_FAULT_LATCHED
} SystemMode_t;
```

FCT is a first-class application mode, not a collection of uncontrolled debug commands.

---

## 11.2 Measurement Service

### Responsibilities

- consume raw ADC buffers;
- validate sampling sequence;
- filter measurements;
- apply calibration;
- convert raw values to engineering units;
- detect stale or implausible samples;
- publish immutable measurement snapshots.

### Driver boundary

ADC driver returns raw counts and acquisition metadata.

```c
typedef struct
{
    uint16_t vcell_raw;
    uint16_t vrc_raw;
    uint16_t vdcdc_raw;
    uint16_t idcdc_raw;
    uint16_t ntc_board_raw;
    uint16_t ntc_external_raw;
    uint8_t ntc_channel;
    uint32_t timestamp_us;
} AdcRawFrame_t;
```

Measurement Service produces converted data.

```c
typedef struct
{
    uint16_t pack_mV;
    uint16_t cell_mV[ACCU_CELL_COUNT];
    int32_t dcdc_current_mA;
    uint16_t dcdc_voltage_mV;
    int16_t board_temperature_dC;
    int16_t cell_temperature_dC[ACCU_CELL_COUNT];
    uint32_t validity_mask;
    uint32_t sequence;
} MeasurementSnapshot_t;
```

Business modules consume snapshots, not ADC registers.

---

## 11.3 Balance Supervisor

### Purpose

Balance Supervisor decides **whether balancing is needed and which cell should receive energy**.

For pack-to-cell balancing, its decisions include:

- evaluate all eight cell voltages;
- determine whether imbalance exceeds the configured threshold;
- select the lowest eligible cell;
- calculate target voltage or stop condition;
- issue a transfer request;
- stop balancing when complete or invalid.

It shall not:

- write HC595 patterns;
- manipulate timer registers;
- calculate physical switch bitmaps;
- directly clear hardware fault flags;
- call HAL.

### Request interface

```c
typedef struct
{
    uint8_t target_cell;
    uint16_t target_voltage_mV;
    uint16_t current_limit_mA;
    uint32_t timeout_ms;
} BalanceRequest_t;

bool BalanceSupervisor_RequestEvaluation(void);
void BalanceSupervisor_HandleMeasurement(
    const MeasurementSnapshot_t *measurement);
```

### Supervisory state machine

```text
DISABLED
   ↓
WAIT_MEASUREMENT
   ↓
EVALUATE
   ├── no balancing needed → WAIT_MEASUREMENT
   └── balancing needed
              ↓
        REQUEST_TRANSFER
              ↓
        WAIT_TRANSFER_READY
              ↓
           MONITOR
        ├── target reached
        ├── timeout
        ├── fault
        └── stop request
              ↓
          STOPPING
              ↓
        WAIT_MEASUREMENT
```

---

## 11.4 Energy Transfer Controller

### Purpose

Energy Transfer Controller owns the controlled transfer from pack/bus to the selected cell.

### Responsibilities

- accept a validated target-cell request;
- validate transfer preconditions;
- request BLC routing;
- wait until routing is ready;
- start PWM and charge-pump functions;
- execute current and/or voltage control;
- saturate duty safely;
- apply anti-windup;
- monitor current, voltage and timeout;
- perform controlled stop;
- report completion or failure.

### It does not decide

- which cell is lowest;
- pack balancing policy;
- FCT pass/fail criteria;
- physical HC595 bit mapping.

### State machine

```text
IDLE
  ↓ request
PRECHECK
  ↓
ROUTING_START
  ↓ EVT_ROUTING_READY
CONTROL_ARM
  ↓
RUNNING
  ├── target reached
  ├── stop request
  ├── soft fault
  └── timeout
        ↓
CONTROL_STOP
        ↓
ROUTING_STOP
        ↓ EVT_ROUTING_STOPPED
IDLE
```

### Fast control split

The fast current-control update may execute in a synchronized ISR or timer callback.

The supervisory state machine remains event-driven.

```text
Fast loop:
raw current → filter → error → PI → duty command → PWM shadow register

Slow loop:
target voltage → voltage PI → current reference
```

Exact controller form and rates are TBD and shall be aligned with the PLECS model before production release.

---

## 11.5 BLC Routing Manager

### Purpose

BLC Routing Manager is the only public owner of balancing routing.

Application, FCT and communication modules shall not write raw HC595 words directly.

### Mandatory output mapping

```text
b15..b7 : Cell0..Cell8
b6      : Cell_L_EVEN
b5      : Cell_L_ODD
b4      : Cell_H_EVEN
b3      : Cell_H_ODD
b2      : EN
b1..b0  : reserved / forced safe
```

### Enable sequence

```text
IDLE
  → LOW selector
  → CELL selection
  → HIGH selector
  → EN
```

### Disable sequence

```text
PWM OFF
  → EN OFF
  → HIGH OFF
  → CELL OFF
  → LOW OFF
```

Each transition shall be represented as a state and shall use a configured delay or hardware-confirmation condition.

### Public API

```c
typedef enum
{
    BLC_ROUTING_IDLE = 0,
    BLC_ROUTING_SET_LOW,
    BLC_ROUTING_SET_CELL,
    BLC_ROUTING_SET_HIGH,
    BLC_ROUTING_ENABLE,
    BLC_ROUTING_READY,
    BLC_ROUTING_DISABLE_EN,
    BLC_ROUTING_CLEAR_HIGH,
    BLC_ROUTING_CLEAR_CELL,
    BLC_ROUTING_CLEAR_LOW,
    BLC_ROUTING_FAULT
} BlcRoutingState_t;

bool BlcRouting_Start(uint8_t target_cell);
void BlcRouting_Stop(void);
void BlcRouting_AbortImmediate(void);
BlcRoutingState_t BlcRouting_GetState(void);
```

### Internal dependency

```text
BLC Routing Manager
       ↓
HC595 Driver
       ↓
SPI Driver / GPIO latch
       ↓
HAL
```

---

## 11.6 Fault Manager

### Authority

Fault Manager has higher authority than:

- Balance Supervisor;
- Energy Transfer Controller;
- FCT;
- Engineering commands;
- Communication commands.

No module may override a latched critical fault.

### Fault classes

```c
typedef enum
{
    FAULT_CLASS_WARNING = 0,
    FAULT_CLASS_CONTROLLED_STOP,
    FAULT_CLASS_IMMEDIATE_STOP,
    FAULT_CLASS_LATCHED
} FaultClass_t;
```

### Immediate-stop path

Examples:

- hardware overcurrent;
- invalid gate state;
- illegal routing state;
- ADC analog watchdog;
- emergency input.

```text
Comparator / ISR
      ↓
PWM_DisableImmediate()
      ↓
BLC_Routing_AbortImmediate()
      ↓
fault latch
      ↓
EVT_FAST_FAULT_LATCHED
```

The physical power-stop action shall occur even when the event queue is full.

### Controlled-stop path

Examples:

- overtemperature;
- stale measurements;
- communication timeout;
- cell outside allowed operating range;
- transfer timeout.

```text
Fault detected
      ↓
Fault Manager
      ↓
Energy Transfer controlled stop
      ↓
Routing shutdown
      ↓
Safe Manager verification
```

---

## 11.7 Safe Manager

### Purpose

Safe Manager coordinates and verifies system-wide safe state.

It is not a replacement for immediate hardware shutdown. It is responsible for complete ordered cleanup and final verification.

### Required safe state

```text
PWM_A              disabled
PWM_B              disabled
CHG_PUMP_PWM       disabled
HC595 EN           0
HIGH selectors     0
cell selection     0
LOW selectors      0
HC595 word         0x0000
HC595 nOE          disabled
relay              OFF
HMI power          OFF when required by mode/fault
NTC MUX            disabled
```

### API

```c
typedef enum
{
    SAFE_REASON_BOOT = 0,
    SAFE_REASON_NORMAL_STOP,
    SAFE_REASON_FCT_CLEANUP,
    SAFE_REASON_TIMEOUT,
    SAFE_REASON_FAULT,
    SAFE_REASON_ABORT
} SafeReason_t;

void SafeManager_Request(SafeReason_t reason);
bool SafeManager_IsReached(void);
```

Safe state is invoked:

- during early startup;
- before and after every FCT test;
- on timeout;
- on command abort;
- on controlled fault;
- after an immediate fault action;
- before firmware reset where possible.

---

## 11.8 Logging Framework

### Levels

```c
typedef enum
{
    LOG_LEVEL_ERROR = 0,
    LOG_LEVEL_WARN,
    LOG_LEVEL_INFO,
    LOG_LEVEL_DEBUG,
    LOG_LEVEL_TRACE
} LogLevel_t;
```

### Rules

- Production release compiles out TRACE and optionally DEBUG.
- ISR logging is prohibited except for compact binary fault capture.
- Log formatting occurs outside ISR context.
- A fixed-size ring buffer is used.
- Overflow counters are retained.
- Logs contain timestamp, module ID, event ID and arguments.
- Sensitive control loops do not use blocking `printf`.

Example:

```c
LOG_INFO(MOD_BALANCE, EVT_BALANCE_START, target_cell, current_limit_mA);
LOG_ERROR(MOD_FAULT, fault_code, detail, system_state);
```

### Backends

- debug UART;
- RS485 diagnostic frame;
- SPI Flash diagnostic record;
- disabled/null backend for minimal production builds.

---

## 11.9 Communication Service

Responsibilities:

- UART/DMA receive;
- frame assembly;
- checksum validation;
- command authorization by system mode;
- response serialization;
- timeout handling.

Communication commands shall call public service APIs.

They shall not expose unrestricted commands such as:

```text
write arbitrary HC595 word
write arbitrary GPIO
set arbitrary timer register
disable fault protection
```

Engineering-only commands must be compile-time and mode controlled.

---

## 11.10 Factory Test Architecture

### Principles

- FCT uses production APIs and drivers.
- Every test has setup, execution, timeout, cleanup and result.
- Every test starts and ends in Safe State.
- FCT does not report PASS for an unobserved physical output.
- Manual and semi-automatic tests are explicitly identified.
- Test outputs use a machine-readable protocol.
- Test IDs and limits match the controlled FCT specification.

### Test flow

```text
FCT command
    ↓
FCT Manager
    ↓
Safe Manager
    ↓
test setup
    ↓
production service / driver API
    ↓
measurement / external observation
    ↓
evaluation
    ↓
cleanup
    ↓
Safe Manager verification
    ↓
result record
```

### CI/CD relationship

CI can verify:

- code builds for all modes;
- static analysis passes;
- unit tests pass;
- state-machine tests pass;
- generated configuration is valid;
- no forbidden dependencies are present;
- FCT protocol schema remains compatible.

Hardware-in-the-loop release qualification can verify:

- FCT test suite execution;
- timing and signal output;
- measurement limits;
- routing sequence;
- safe-state behavior;
- firmware and fixture version traceability.

---

## 12. Driver Architecture

## 12.1 Driver responsibilities

Drivers implement:

- peripheral initialization;
- bounded transactions;
- interrupt/DMA callback translation;
- raw input/output;
- hardware status;
- immediate hardware disable when required.

Drivers do not implement:

- balancing policy;
- engineering-unit conversion;
- FCT acceptance limits;
- communication commands;
- system modes.

## 12.2 Public driver examples

```c
bool AdcDriver_Start(void);
bool AdcDriver_GetCompletedFrame(AdcRawFrame_t *frame);

bool PwmDriver_Start(void);
void PwmDriver_Stop(void);
void PwmDriver_StopImmediate(void);
bool PwmDriver_SetDutyQ15(uint16_t duty_q15);

bool Hc595Driver_Write(uint16_t word);
void Hc595Driver_DisableOutputs(void);

bool NtcMuxDriver_Select(uint8_t channel);
void NtcMuxDriver_Disable(void);

bool FlashDriver_ReadJedecId(uint32_t *id);
```

`Hc595Driver_Write()` remains internal to the service/driver boundary and is not visible to the application layer.

---

## 13. Configuration Architecture

Configuration is split into:

```text
Compile-time board configuration
Control and safety limits
Factory calibration
Runtime operating parameters
```

### 13.1 Compile-time board configuration

Examples:

```c
#define ACCU_CELL_COUNT             (8U)
#define BOARD_REVISION              BOARD_REV_01
#define EVENT_QUEUE_CAPACITY        (32U)
#define LOG_BUFFER_SIZE_BYTES       (1024U)
```

### 13.2 Control configuration

```c
typedef struct
{
    TimingConfig_t timing;
    uint16_t balance_start_delta_mV;
    uint16_t balance_stop_delta_mV;
    uint16_t max_cell_charge_current_mA;
    uint16_t max_dcdc_voltage_mV;
    uint32_t transfer_timeout_ms;
} ControlConfig_t;
```

### 13.3 Calibration

Calibration contains ADC gain and offset values and shall include:

- version;
- CRC;
- applicable board revision;
- calibration timestamp or production record identifier;
- validity marker.

---

## 14. Static Memory Policy

The firmware shall not use dynamic allocation.

Use:

- fixed-size event queue;
- fixed-size communication buffers;
- fixed-size log ring;
- statically allocated ADC DMA buffers;
- statically allocated measurement snapshots;
- compile-time-limited command and test tables.

Large buffers shall be documented in a memory budget.

Stack usage shall be reviewed for:

- interrupt nesting;
- logging;
- communication parsing;
- FCT result generation.

---

## 15. Startup Sequence

```text
Reset
  ↓
Platform_EarlySafeInit()
  - force critical GPIO reset levels
  - PWM pins inactive
  - HC595 nOE disabled
  - relay off
  ↓
clock initialization
  ↓
watchdog initialization
  ↓
GPIO / DMA / ADC / timer / communication initialization
  ↓
SafeManager_Request(BOOT)
  ↓
self-check
  ↓
load and validate configuration/calibration
  ↓
select system mode
  ↓
publish EVT_SYSTEM_STARTED
```

Hardware pull-up/pull-down resistors shall ensure a safe condition before firmware takes control.

---

## 16. Top-Level Operating State Machine

```text
BOOT
  ↓
SELF_TEST
  ├── fail → FAULT_LATCHED
  └── pass
          ↓
       STANDBY
      ├── Normal command → NORMAL
      ├── Engineering authorization → ENGINEERING
      └── FCT boot condition → FCT

NORMAL / ENGINEERING / FCT
      ├── controlled stop → STANDBY
      └── critical fault → FAULT_LATCHED

FAULT_LATCHED
      └── validated clear + safe conditions → STANDBY or reset
```

Mode changes are owned by System Manager.

---

## 17. Folder Structure

```text
Core/
├── Inc/
├── Src/
│
App/
├── system/
│   ├── system_manager.c
│   └── system_mode.c
├── balancing/
│   └── balance_supervisor.c
├── fct/
│   ├── fct_manager.c
│   ├── fct_protocol.c
│   └── fct_tests_*.c
└── engineering/
    └── engineering_commands.c

Services/
├── measurement/
│   ├── measurement_service.c
│   ├── measurement_conversion.c
│   └── measurement_filter.c
├── energy_transfer/
│   ├── energy_transfer.c
│   ├── current_controller.c
│   └── voltage_controller.c
├── blc_routing/
│   ├── blc_routing.c
│   └── blc_mapping.c
├── safety/
│   ├── fault_manager.c
│   └── safe_manager.c
├── communication/
├── logging/
├── diagnostics/
└── configuration/

Drivers/
├── adc/
├── pwm/
├── hc595/
├── ntc_mux/
├── flash/
├── uart/
├── rs485/
├── relay/
└── board_io/

Platform/
├── stm32f1xx_hal/
├── startup/
├── linker/
└── board/

Tests/
├── unit/
├── integration/
├── state_machine/
├── simulation/
└── hil/

Docs/
├── architecture/
├── requirements/
├── fct/
└── interfaces/
```

---

## 18. Public API and Ownership Rules

### Rule 1

Only the owning module may modify its internal state.

### Rule 2

Application modules use public APIs and events.

### Rule 3

No application module includes STM32 HAL headers.

### Rule 4

Only BLC Routing Manager can command balancing routing.

### Rule 5

Only Energy Transfer Controller can command balancing PWM during operation.

### Rule 6

Fault Manager and Safe Manager may issue stop commands to lower layers.

### Rule 7

FCT uses the same APIs as production logic, except for explicitly approved low-level driver characterization tests.

### Rule 8

All APIs return explicit status.

```c
typedef enum
{
    STATUS_OK = 0,
    STATUS_BUSY,
    STATUS_INVALID_ARG,
    STATUS_INVALID_STATE,
    STATUS_TIMEOUT,
    STATUS_HW_ERROR,
    STATUS_DENIED
} Status_t;
```

---

## 19. Testability Requirements

Every state-machine module shall expose:

- initialization;
- event handler or process function;
- current state getter;
- diagnostic counters;
- deterministic reset;
- dependency interfaces that can be mocked in host tests.

Business modules shall avoid direct reads of global time. Time is passed in or accessed through an abstract monotonic-clock interface.

Example:

```c
void EnergyTransfer_HandleEvent(
    EnergyTransfer_t *instance,
    const Event_t *event,
    uint32_t now_ms);
```

This permits deterministic CI unit tests.

---

## 20. CI/CD Release Gates

A release candidate shall satisfy:

1. clean build with warnings treated as errors;
2. formatting and static-analysis checks;
3. no forbidden application-to-HAL dependencies;
4. unit tests for conversion, selection and limit logic;
5. state-machine transition coverage;
6. fault-injection tests;
7. event-queue overflow tests;
8. safe-state tests;
9. configuration CRC/version tests;
10. FCT protocol compatibility tests;
11. HIL FCT suite for release hardware;
12. generated software bill of materials and version manifest.

---

## 21. Open Items

| ID | Open item | Owner / source |
|---|---|---|
| OI-001 | PWM switching frequency | Power design + PLECS tuning |
| OI-002 | Current-control loop rate | Control design |
| OI-003 | Voltage-control loop rate | Control design |
| OI-004 | ADC trigger point relative to PWM | Power/control design |
| OI-005 | PWM_A/PWM_B phase relationship and dead time | Schematic + PLECS |
| OI-006 | Pack-to-cell current limit | Product requirement |
| OI-007 | Cell target and stop criteria | Balancing requirement |
| OI-008 | HC595 inter-step routing delays | Gate/switch characterization |
| OI-009 | Exact GPIO active levels | Schematic and first-board measurement |
| OI-010 | Fault thresholds and recovery policy | Safety requirement |
| OI-011 | Communication baud rates and protocol | Interface requirement |
| OI-012 | Flash part number and memory map | BOM + memory design |
| OI-013 | Watchdog timeout | Timing and worst-case execution analysis |
| OI-014 | FCT entry mechanism and authorization | Production process |

---

## 22. Recommended Next Design Documents

This architecture shall be followed by:

1. `ACCU_8S_FW_Module_Interface_Spec_v0.1`
2. `ACCU_8S_Event_Catalog_v0.1`
3. `ACCU_8S_Fault_Catalog_v0.1`
4. `ACCU_8S_Timing_and_Control_Config_v0.1`
5. `ACCU_8S_BLC_Routing_State_Machine_v0.1`
6. `ACCU_8S_Energy_Transfer_State_Machine_v0.1`
7. `ACCU_8S_FCT_Protocol_v0.1`

---

## 23. Architecture Summary

The ACCU 8S firmware uses a cooperative event-driven architecture on STM32F103CBT6.

The design intentionally separates:

```text
Balancing policy
      ↓
Energy-transfer control
      ↓
BLC routing
      ↓
Device drivers
      ↓
Hardware
```

FCT and production application share the same production interfaces.

Fault Manager has highest authority, while Safe Manager performs complete ordered shutdown and verification.

All memory is statically allocated. Hard real-time functions use timers, DMA and short ISRs. Supervisory logic uses events and non-blocking state machines.

The product target is an eight-cell, pack-to-cell balancing system. Exact PWM and control-loop timing values remain centralized TBD parameters until the PLECS model and physical hardware are jointly characterized.
