# ACCU 8S Active Balancing System
## Solution Architecture Document
Version: 0.1 (Generated from available HW/FW documents)

---

# 1. Purpose

This document describes the overall system architecture of the **8S Active Battery Balancing System** so that future engineers or AI agents can quickly understand:

- Hardware topology
- Firmware architecture
- Peripheral mapping
- State machines
- Safety concepts
- Balancing sequence requirements
- Known assumptions and unknown items

---

# 2. System Overview

```text
8S Battery Pack
       │
       ▼
Cell Voltage / Temperature Acquisition
       │
       ▼
STM32F103CBT6 Controller
       │
 ┌─────┼──────────────────┐
 │     │                  │
 ▼     ▼                  ▼
Balancing Driver      Communication
(DCDC + HC595)        RS485 / BLE
 │
 ▼
Energy Transfer Between Cells
```

---

# 3. Main Hardware Blocks

## 3.1 Controller

MCU:

```text
STM32F103CBT6
```

Functions:

- ADC acquisition
- PWM generation
- Balancing sequencing
- Protection handling
- Communication
- Logging

---

## 3.2 Active Balancing Block

Signals:

```text
PWM_A
PWM_B
CHG_PUMP_PWM
VDCDC_ADC
IDCDC_ADC
```

Likely topology:

- Bidirectional DCDC
- Flyback balancing
- Cell-to-cell energy transfer

Exact topology still requires detailed balancing schematic.

---

## 3.3 Cell Selection Network

Implemented using:

```text
2 × 74HC595
```

Purpose:

- Select target cells
- Select ODD/EVEN path
- Enable balancing switch matrix

---

## 3.4 Temperature Monitoring

### External NTC

8 NTC channels:

```text
NTC1 ~ NTC8
```

MUX:

```text
SN74LV4051
```

ADC:

```text
PA5
```

### On-board Temperature

ADC:

```text
PA4
```

---

## 3.5 Communication

### RS485

Purpose:

- HMI
- Debug
- Upper BMS

### BLE/WIFI

Purpose:

- Mobile App
- Diagnostics
- Wireless monitoring

---

# 4. Firmware Architecture

```text
Application Layer
        │
Balancing Manager
        │
Safety Manager
        │
Service Layer
        │
Drivers/HAL
        │
Hardware
```

---

# 5. Layer Description

## 5.1 Drivers Layer

Contains:

- ADC Driver
- PWM Driver
- SPI Driver
- Flash Driver
- UART Driver
- GPIO Driver
- Relay Driver

---

## 5.2 Service Layer

Contains:

- Cell measurement
- NTC service
- Filtering
- Diagnostics
- Data logging
- Communication services

---

## 5.3 Safety Layer

Responsibilities:

- Over Voltage
- Under Voltage
- Over Current
- Over Temperature
- ADC fault
- SPI fault
- Sequence timeout
- Watchdog

Safety action:

```text
Disable PWM
Disable EN
HC595 = 0x0000
```

---

## 5.4 Balancing Manager

Responsibilities:

- Select source cell
- Select destination cell
- Execute balancing sequence
- Manage DCDC

---

## 5.5 Application Layer

Responsibilities:

- System scheduler
- HMI
- Logging
- Communication protocol
- State transitions

---

# 6. Peripheral Mapping

## ADC

| Signal | MCU |
|---------|------|
| VCELL | PB0 |
| VRC | PB1 |
| VDCDC | PA6 |
| IDCDC | PA7 |
| EXT_NTC | PA5 |
| PCB_NTC | PA4 |

---

## PWM

| Function | MCU |
|-----------|------|
| PWM_A | PA8 |
| PWM_B | PA11 |
| CHG_PUMP | PB7 |

---

## SPI1

Used for:

```text
74HC595 balancing driver
```

Pins:

```text
PB3 SCK
PB5 MOSI
PA15 LATCH
PB4 nOE
PB6 nMR
```

---

## SPI2

Used for:

```text
External Flash
```

---

## UART

### UART2

RS485

### UART1

BLE/WIFI

---

# 7. HC595 Mapping

```text
b15..b7 -> Cell0..Cell8
b6      -> Cell_L_EVEN
b5      -> Cell_L_ODD
b4      -> Cell_H_EVEN
b3      -> Cell_H_ODD
b2      -> EN
b1,b0   -> Reserved
```

---

# 8. Mandatory Cell Selection Sequence

The following sequence MUST always be respected.

## Step 0

```text
IDLE
0x0000
```

---

## Step 1

Enable LOW selector.

```text
Cell_L_ODD
or
Cell_L_EVEN
```

Wait:

```text
10 ms
```

---

## Step 2

Enable cell taps.

Wait:

```text
10 ms
```

---

## Step 3

Enable HIGH selector.

Wait:

```text
10 ms
```

Voltage may be measured here.

---

## Step 4

Enable balancing:

```text
EN = 1
```

PWM may start after this step.

---

## Shutdown Sequence

Reverse order:

```text
PWM OFF
EN OFF
HIGH OFF
CELL OFF
LOW OFF
IDLE
```

---

# 9. Recommended State Machine

```text
BOOT
 ↓
INIT
 ↓
MEASURE
 ↓
IDLE
 ↓
PREPARE_BALANCE
 ↓
SELECT_CELL
 ↓
ENABLE
 ↓
BALANCING
 ↓
STOP
 ↓
MEASURE
```

Fault path:

```text
ANY STATE
      ↓
FAULT
      ↓
SAFE_STATE
```

---

# 10. Scheduler Recommendation

## 1 ms

- Current sampling
- PWM loop
- Fault monitoring

## 10 ms

- Cell voltage acquisition
- Balancing decisions

## 100 ms

- NTC scan
- Diagnostics

## 500 ms

- Communication update

## 1 second

- Flash logging

---

# 11. Safety Requirements

Never:

- Change cell while PWM active
- Enable EN before sequence complete
- Skip IDLE state
- Enable unsupported HC595 combinations

All illegal states must force:

```text
SAFE_STATE
```

---

# 12. Known Unknowns

Still required:

1. Detailed balancing schematic
2. DCDC topology
3. Current limits
4. PWM frequency
5. Deadtime
6. RS485 protocol
7. Calibration constants
8. Balancing algorithm strategy

---

# 13. Suggested Firmware Modules

```text
app/
balancing/
measurement/
protection/
communication/
storage/
drivers/
middleware/
```

Example:

```text
balancing_manager.c
cell_measurement.c
ntc_service.c
fault_manager.c
flash_logger.c
rs485_service.c
hc595_driver.c
```

---

# 14. Conclusion

Current understanding is sufficient to develop:

- Firmware framework
- Drivers
- Scheduler
- State machines
- Safety architecture

Power-stage control details still require additional hardware documentation.


# 15. Updated Understanding of Balancing Topology (v0.2)

## 15.1 Confirmed Topology

Based on the BLC flow diagram, the system topology is confirmed as:

```text
Battery PACK
      ↓
   DC/DC Stage
      ↓
      SW
      ↓
     MUX
      ↓
 Selected Cell
```

This means the architecture is:

```text
PACK → CELL Active Balancing
```

and NOT direct:

```text
CELL → CELL
```

---

## 15.2 Consequences for Firmware

Balancing manager only needs:

```c
Balancing_Start(uint8_t target_cell);
```

instead of:

```c
Balancing_Start(src_cell, dst_cell);
```

because the energy source is always the PACK.

---

## 15.3 Updated FW Architecture

```text
Application
      ↓
Balancing Algorithm
      ↓
Pack-to-Cell Manager
      ↓
BLC Routing FSM
      ↓
Power Stage FSM
      ↓
Drivers
```

---

## 15.4 Separation of Responsibilities

### Balancing Algorithm

Responsible for:

- Determining whether balancing is required
- Selecting target cell
- Start/stop conditions
- Delta-V strategy

Questions answered:

```text
WHEN ?
WHICH CELL ?
```

---

### BLC Routing FSM

Responsible for:

```text
HOW TO CONNECT THE CELL ?
```

Sequence:

```text
IDLE
↓
LOW selector
↓
CELL selector
↓
HIGH selector
↓
EN
```

This routing sequence MUST be respected.

---

### Power Stage FSM

Responsible for:

```text
HOW TO TRANSFER ENERGY ?
```

Functions:

- PWM start
- Soft-start
- Current regulation
- Soft-stop
- Fault handling

---

## 15.5 Recommended Balancing Flow

```text
Measure all cells
        ↓
Find lowest cell
        ↓
Check balancing conditions
        ↓
Execute BLC routing sequence
        ↓
Enable EN
        ↓
Start PWM
        ↓
PACK → Selected Cell
        ↓
Monitor voltage/current/temperature
        ↓
Stop PWM
        ↓
Disable EN
        ↓
Release routing
```

---

## 15.6 Recommended Algorithm

Typical implementation:

```c
target = FindLowestCell();

delta = Vmax - Vmin;

if(delta > BAL_START_TH)
{
    BLC_Start(target);
}
```

Potential stop conditions:

```c
delta < BAL_STOP_TH
or timeout
or over temperature
or over current
or fault
```

---

## 15.7 Important Note

The document named `BLC_sequence` is NOT the balancing algorithm itself.

It defines:

1. Cell routing sequence
2. Switch enabling order
3. Safe connection sequence
4. Timing constraints

The actual balancing algorithm remains a higher-level firmware function.
