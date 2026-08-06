# Balancing System Architecture

> **Solution Architect View** | Version: 1.0 | Date: 2026-07-01

---

## 1. System Overview

### 1.1 Balancing Block Diagram

```mermaid
graph TB
    subgraph "MCU Layer"
        STM32[STM32F103CBT6]
        SPI1[SPI1]
        ADC1[ADC1]
        ADC2[ADC2]
        TIM1[TIM1 PWM]
        TIM4[TIM4 PWM]
    end

    subgraph "IO Expansion"
        HC595_1[74HC595 #1]
        HC595_2[74HC595 #2]
    end

    subgraph "Multiplexer"
        MUX[74LV4051<br/>8-Ch MUX]
    end

    subgraph "Power Stage"
        SWITCH[Switch 15V]
        DCDC[DCDC Buck<br/>Pack→Cell]
        BOOST[Boost<br/>Power Supply]
    end

    subgraph "Battery Pack"
        C1[Cell 1]
        C2[Cell 2]
        C8[Cell 8]
    end

    subgraph "Sensors"
        NTC[NTC x8]
        GAIN[Gain x0.0866]
    end

    %% MCU connections
    STM32 -->|SPI1 MOSI/SCK/NSS| SPI1
    STM32 -->|PB0| ADC1
    STM32 -->|PB1| ADC1
    STM32 -->|PA6| ADC1
    STM32 -->|PA7| ADC2
    STM32 -->|PA5| ADC1
    STM32 -->|PA4| ADC1
    STM32 -->|PA8/PA11| TIM1
    STM32 -->|PB7| TIM4

    %% SPI to HC595
    SPI1 --> HC595_1
    HC595_1 --> HC595_2

    %% HC595 to MUX
    HC595_2 -->|A,B,C,INH| MUX
    HC595_2 -->|ENA| SWITCH

    %% MUX connections
    MUX -->|Cell Voltage| GAIN
    GAIN -->|Scaled V| ADC1
    MUX -->|NTC| NTC
    NTC -->|NTC Signal| ADC1

    %% Power stage
    C1 -->|Pack V| DCDC
    C2 -->|Pack V| DCDC
    C8 -->|Pack V| DCDC
    DCDC -->|15V| SWITCH
    SWITCH -->|15V Out| MUX
    DCDC -->|PWM A/B| TIM1

    BOOST -->|Power| STM32
    BOOST -->|PWM| TIM4
```

---

## 2. Module Architecture

### 2.1 Module Dependency Diagram

```mermaid
graph LR
    subgraph "Layer 0 - Hardware Abstraction"
        HAL_SPI[HAL_SPI]
        HAL_ADC[HAL_ADC]
        HAL_TIM[HAL_TIM]
        HAL_GPIO[HAL_GPIO]
    end

    subgraph "Layer 1 - Device Drivers"
        DRV_HC595[Driver_74HC595]
        DRV_MUX[Driver_74LV4051]
        DRV_DCDC[Driver_DCDC]
        DRV_BOOST[Driver_BOOST]
    end

    subgraph "Layer 2 - Business Logic"
        BLC_MEASURE[Balancing_Measure]
        BLC_DECIDE[Balancing_Decide]
        BLC_CONTROL[Balancing_Control]
        SAF_MONITOR[Safety_Monitor]
    end

    subgraph "Layer 3 - Application"
        APP_MAIN[App_Main]
        HMI_UPDATE[HMI_Update]
        OTA_HANDLER[OTA_Handler]
    end

    %% Dependencies
    DRV_HC595 --> HAL_SPI
    DRV_MUX --> DRV_HC595
    DRV_DCDC --> HAL_TIM
    DRV_BOOST --> HAL_TIM

    BLC_MEASURE --> DRV_MUX
    BLC_MEASURE --> DRV_HC595
    BLC_MEASURE --> HAL_ADC
    BLC_DECIDE --> BLC_MEASURE
    BLC_CONTROL --> BLC_DECIDE
    BLC_CONTROL --> DRV_DCDC
    SAF_MONITOR --> HAL_ADC

    APP_MAIN --> BLC_MEASURE
    APP_MAIN --> BLC_CONTROL
    APP_MAIN --> SAF_MONITOR
    APP_MAIN --> HMI_UPDATE
```

### 2.2 Module Responsibilities

| Module | Layer | Responsibility | Public APIs |
|--------|-------|---------------|------------|
| `HAL_SPI` | L0 | SPI hardware abstraction | `spi_init()`, `spi_transfer()` |
| `HAL_ADC` | L0 | ADC hardware abstraction | `adc_init()`, `adc_read()` |
| `HAL_TIM` | L0 | Timer/PWM hardware abstraction | `tim_init()`, `pwm_set_duty()` |
| `HAL_GPIO` | L0 | GPIO hardware abstraction | `gpio_init()`, `gpio_set()` |
| `Driver_74HC595` | L1 | Shift register control | `hc595_init()`, `hc595_send()` |
| `Driver_74LV4051` | L1 | Multiplexer control | `mux_init()`, `mux_select_channel()` |
| `Driver_DCDC` | L1 | DCDC converter control | `dcdc_init()`, `dcdc_enable()`, `dcdc_set_power()` |
| `Driver_BOOST` | L1 | Boost converter control | `boost_init()`, `boost_enable()` |
| `Balancing_Measure` | L2 | Cell measurement | `blc_measure_all_cells()`, `blc_measure_single()` |
| `Balancing_Decide` | L2 | Decision algorithm | `blc_calculate()`, `blc_should_balance()` |
| `Balancing_Control` | L2 | Balancing execution | `blc_enable()`, `blc_disable()` |
| `Safety_Monitor` | L2 | Safety checks | `safety_check_all()`, `safety_is_ok()` |
| `App_Main` | L3 | Main application loop | `app_init()`, `app_main_loop()` |

---

## 3. Data Flow Architecture

### 3.1 Main Balancing Flow

```mermaid
sequenceDiagram
    participant MAIN as App_Main
    participant MEASURE as Balancing_Measure
    participant DECIDE as Balancing_Decide
    participant CONTROL as Balancing_Control
    participant SAF as Safety_Monitor
    participant HC595 as Driver_74HC595
    participant MUX as Driver_74LV4051
    participant ADC as HAL_ADC
    participant DCDC as Driver_DCDC

    loop Every 10ms (Main Loop)
        MAIN->>MEASURE: trigger_measurement()

        loop For each cell (0-7)
            MEASURE->>HC595: select_cell(cell_index)
            Note over HC595,MUX: Step1→Step2→Step3 (10ms each)
            HC595->>MUX: set_channel(cell_index)
            MUX->>MUX: Connect cell voltage & NTC
            MEASURE->>ADC: read_voltage()
            MEASURE->>ADC: read_ntc()
            MEASURE-->>MAIN: cell_data[i]
        end

        MAIN->>SAF: check_all_safety()
        SAF-->>MAIN: safety_ok?

        alt safety_ok == true
            MAIN->>DECIDE: calculate_balancing(cell_data)
            DECIDE-->>MAIN: balance_target?

            alt balance_target != NONE
                MAIN->>CONTROL: enable_balance(balance_target)
                CONTROL->>DCDC: enable()
                DCDC->>DCDC: Start PWM
                DCDC->>DCDC: 96V → 15V
            else
                MAIN->>CONTROL: disable_balance()
                CONTROL->>DCDC: disable()
            end
        else safety_ok == false
            MAIN->>CONTROL: emergency_stop()
            MAIN->>MAIN: Log fault
        end
    end
```

### 3.2 Measurement Timing

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                   MEASUREMENT TIMING (400ms per full scan)                 │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  Per Excel BLC_sequence sheet: 4-step sequence, each step = 10ms           │
│  Per Excel Cell_V sheet: V_CELL sample rate = 10ms                        │
│                                                                              │
│  Cell 0: [Step1 10ms][Step2 10ms][Step3 10ms][Step4 10ms][Settle 10ms]   │
│                                                     ↑ V_CELL readable here  │
│  Cell 1: [Step1 10ms][Step2 10ms][Step3 10ms][Step4 10ms][Settle 10ms]   │
│  ...                                                                        │
│  Cell 7: [Step1 10ms][Step2 10ms][Step3 10ms][Step4 10ms][Settle 10ms]   │
│                                                                              │
│  Total: 8 cells × (4×10ms + 10ms settle) = 8 × 50ms = 400ms per scan     │
│                                                                              │
│  ⚠️  HC595 sequence is SEPARATE from balancing enable.                     │
│      - 4-step MUX sequence → measure cell voltage                          │
│      - Step4 does NOT enable balancing automatically                       │
│      - Balancing decision: measure all 8 cells → calculate ΔV             │
│      - If ΔV > threshold: enable balancing for cells above average        │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

---

## 4. Hardware Signal Map

### 4.1 SPI1 Connection (74HC595)

| MCU Pin | Signal | HC595 Pin | Function |
|---------|--------|-----------|----------|
| PB3 | SPI1_SCK | SH_CP | Shift register clock |
| PB5 | SPI1_MOSI | DS | Serial data in |
| PA15 | SPI1_NSS | ST_CP | Latch (output enable) |
| PB4 | GPIO | /OE | Output enable (active low) |
| PB6 | GPIO | /MR | Master reset (active low) |

### 4.2 MUX Control (74LV4051)

| MCU Pin | Signal | MUX Pin | Function |
|---------|--------|---------|----------|
| PC13 | GPIO | A | Channel select bit 0 |
| PC14 | GPIO | B | Channel select bit 1 |
| PC15 | GPIO | C | Channel select bit 2 |
| PB9 | GPIO | INH | Inhibit (active low) |
| PB2 | GPIO | - | Extra control |

### 4.3 ADC Channels

| ADC Channel | MCU Pin | Signal | Purpose |
|------------|---------|--------|---------|
| ADC1_IN8 | PB0 | V_CELL | Cell voltage (via MUX + Gain) |
| ADC1_IN9 | PB1 | V_RC | Cell resistance |
| ADC1_IN6 | PA6 | V_DCDC | DCDC output voltage |
| ADC2_IN7 | PA7 | I_DCDC | DCDC output current |
| ADC1_IN4 | PA4 | NTC_OB | On-board NTC |
| ADC1_IN5 | PA5 | NTC_EX | External NTC (via MUX) |

### 4.4 PWM Outputs

| PWM | MCU Pin | Timer | Channel | Function |
|-----|---------|-------|---------|----------|
| DCDC_A | PA8 | TIM1 | CH1 | DCDC PWM A |
| DCDC_B | PA11 | TIM1 | CH4 | DCDC PWM B |
| BOOST | PB7 | TIM4 | CH2 | Boost PWM |

---

## 5. Module Specifications

### 5.1 HAL_SPI

```c
/**
 * @file hal_spi.h
 * @brief SPI Hardware Abstraction Layer
 */

#ifndef HAL_SPI_H
#define HAL_SPI_H

#include <stdint.h>

/**
 * @brief SPI configuration structure
 */
typedef struct {
    uint32_t baudrate;      // SPI clock speed (Hz)
    uint8_t  cpol;          // Clock polarity (0 or 1)
    uint8_t  cpha;          // Clock phase (0 or 1)
    uint8_t  bit_order;     // 0 = LSB first, 1 = MSB first
} spi_config_t;

/**
 * @brief Initialize SPI peripheral
 * @param config SPI configuration
 * @return 0 on success, negative on error
 */
int hal_spi_init(const spi_config_t* config);

/**
 * @brief Transfer data via SPI
 * @param tx_data Transmit buffer
 * @param rx_data Receive buffer (can be NULL)
 * @param len Number of bytes to transfer
 * @return 0 on success, negative on error
 */
int hal_spi_transfer(const uint8_t* tx_data, uint8_t* rx_data, uint16_t len);

#endif // HAL_SPI_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_SPI_01 | Init with valid config | {1MHz, 0, 0, 1} | Return 0 |
| TC_SPI_02 | Transfer 2 bytes | {0xAA, 0xBB} | Correct data on MOSI |
| TC_SPI_03 | Receive-only transfer | tx=NULL, len=2 | Read 2 bytes from MISO |

---

### 5.2 HAL_ADC

```c
/**
 * @file hal_adc.h
 * @brief ADC Hardware Abstraction Layer
 */

#ifndef HAL_ADC_H
#define HAL_ADC_H

#include <stdint.h>

/**
 * @brief ADC configuration
 */
typedef struct {
    uint8_t  channel;       // ADC channel (0-15)
    uint32_t sample_time;   // Sample time in cycles
    uint8_t  resolution;   // 8, 10, 12, or 16 bit
} adc_config_t;

/**
 * @brief Initialize ADC peripheral
 * @param config ADC configuration
 * @return 0 on success, negative on error
 */
int hal_adc_init(const adc_config_t* config);

/**
 * @brief Read ADC value (blocking)
 * @param channel ADC channel to read
 * @return ADC value (0-4095 for 12-bit)
 */
uint16_t hal_adc_read(uint8_t channel);

/**
 * @brief Read ADC with DMA (non-blocking)
 * @param channel ADC channel
 * @param buffer Buffer to store values
 * @param count Number of samples
 * @return 0 on success, negative on error
 */
int hal_adc_read_dma(uint8_t channel, uint16_t* buffer, uint16_t count);

#endif // HAL_ADC_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_ADC_01 | Read V_CELL (PB0) | channel=8 | Value 0-4095 |
| TC_ADC_02 | Read NTC (PA5) | channel=5 | Value varies with temp |
| TC_ADC_03 | DMA read 8 samples | count=8 | 8 values in buffer |

---

### 5.3 HAL_TIM (PWM)

```c
/**
 * @file hal_tim.h
 * @brief Timer/PWM Hardware Abstraction Layer
 */

#ifndef HAL_TIM_H
#define HAL_TIM_H

#include <stdint.h>

/**
 * @brief PWM configuration
 */
typedef struct {
    uint8_t  timer_id;      // Timer ID (1, 2, 3, 4)
    uint8_t  channel;       // Channel (1-4)
    uint32_t frequency;     // PWM frequency (Hz)
    uint8_t  duty_cycle;    // Duty cycle (0-100)
} pwm_config_t;

/**
 * @brief Initialize PWM
 * @param config PWM configuration
 * @return 0 on success, negative on error
 */
int hal_pwm_init(const pwm_config_t* config);

/**
 * @brief Set PWM duty cycle
 * @param timer_id Timer ID
 * @param channel Channel
 * @param duty_cycle Duty cycle (0-100)
 * @return 0 on success, negative on error
 */
int hal_pwm_set_duty(uint8_t timer_id, uint8_t channel, uint8_t duty_cycle);

/**
 * @brief Enable PWM output
 * @param timer_id Timer ID
 * @param channel Channel
 * @return 0 on success, negative on error
 */
int hal_pwm_enable(uint8_t timer_id, uint8_t channel);

/**
 * @brief Disable PWM output
 * @param timer_id Timer ID
 * @param channel Channel
 * @return 0 on success, negative on error
 */
int hal_pwm_disable(uint8_t timer_id, uint8_t channel);

#endif // HAL_TIM_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_PWM_01 | Init TIM1 CH1 100kHz | freq=100000 | PWM running |
| TC_PWM_02 | Set 25% duty | duty=25 | 25% on oscilloscope |
| TC_PWM_03 | Enable/Disable | enable/disable | PWM on/off |

---

### 5.4 Driver_74HC595

```c
/**
 * @file drv_hc595.h
 * @brief 74HC595 Shift Register Driver
 * 
 * @note CRITICAL: Follow sequence L→H→EN for safe operation
 */

#ifndef DRV_HC595_H
#define DRV_HC595_H

#include <stdint.h>

/**
 * @brief HC595 control bits
 */
typedef struct {
    uint8_t cell_select;    // Cell 0-7 (b8-b15)
    uint8_t control_bits;   // L_EVEN, L_ODD, H_EVEN, H_ODD, EN
} hc595_data_t;

/**
 * @brief Control bit definitions (from 74HC595 #2)
 */
#define HC595_L_EVEN   (1 << 1)   // b1 - LOW side EVEN cells
#define HC595_L_ODD    (1 << 2)   // b2 - LOW side ODD cells  
#define HC595_H_EVEN   (1 << 3)   // b3 - HIGH side EVEN cells
#define HC595_H_ODD    (1 << 4)   // b4 - HIGH side ODD cells
#define HC595_EN       (1 << 5)   // b5 - Enable DCDC

/**
 * @brief Cell mask (from 74HC595 #1)
 */
#define HC595_CELL_MASK(cell) ((cell == 0) ? 0x01 : \
                               (cell == 1) ? 0xC0 : \
                               (cell == 2) ? 0x30 : \
                               (cell == 3) ? 0x0C : \
                               (cell == 4) ? 0x03 : \
                               (cell == 5) ? 0xC0 : \
                               (cell == 6) ? 0x30 : 0x0C)

/**
 * @brief Initialize 74HC595 driver
 * @return 0 on success, negative on error
 */
int drv_hc595_init(void);

/**
 * @brief Send 16-bit data to cascaded 74HC595
 * @param byte1 High byte (74HC595 #1 - cells)
 * @param byte2 Low byte (74HC595 #2 - control)
 * @return 0 on success, negative on error
 */
int drv_hc595_send(uint8_t byte1, uint8_t byte2);

/**
 * @brief Set all outputs to LOW (safe state)
 * @return 0 on success, negative on error
 */
int drv_hc595_reset(void);

/**
 * @brief Execute selection sequence for a cell
 * 
 * Sequence: IDLE → Step1 → Step2 → Step3 → Step4 → END
 * 
 * @param cell Cell index (0-7)
 * @param enable_balancing If true, set EN bit (Step4)
 * @param delay_ms Delay between steps (typically 10ms)
 * @return 0 on success, negative on error
 * 
 * @note For measurement only: set enable_balancing=false
 * @note For balancing: set enable_balancing=true
 */
int drv_hc595_select_cell(uint8_t cell, bool enable_balancing, uint32_t delay_ms);

#endif // DRV_HC595_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_HC595_01 | Init | - | GPIO configured, reset done |
| TC_HC595_02 | Reset | - | All outputs LOW (0x00, 0x00) |
| TC_HC595_03 | Select Cell 1 (ODD) | cell=1, bal=false | Sequence 0x00,0x20→0xC0,0x30→0xC0,0x38 |
| TC_HC595_04 | Select Cell 2 (EVEN) | cell=2, bal=false | Sequence 0x00,0x10→0x30,0x30→0x30,0x38 |
| TC_HC595_05 | Enable balancing | cell=1, bal=true | Add Step4: 0xC0,0x78 |
| TC_HC595_06 | Verify timing | delay=10ms | 10ms between steps |

---

### 5.5 Driver_74LV4051 (MUX)

```c
/**
 * @file drv_mux.h
 * @brief 74LV4051 8-Channel Multiplexer Driver
 */

#ifndef DRV_MUX_H
#define DRV_MUX_H

#include <stdint.h>

/**
 * @brief Initialize MUX driver
 * @return 0 on success, negative on error
 */
int drv_mux_init(void);

/**
 * @brief Select MUX channel
 * @param channel Channel 0-7
 * @return 0 on success, negative on error
 * 
 * @note This connects the selected channel to:
 *       - Cell voltage (through Gain) for ADC reading
 *       - NTC (for temperature reading)
 */
int drv_mux_select_channel(uint8_t channel);

/**
 * @brief Enable MUX (set INH low)
 * @return 0 on success, negative on error
 */
int drv_mux_enable(void);

/**
 * @brief Disable MUX (set INH high)
 * @return 0 on success, negative on error
 */
int drv_mux_disable(void);

#endif // DRV_MUX_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_MUX_01 | Init | - | GPIO configured, MUX disabled |
| TC_MUX_02 | Select channel 0 | channel=0 | A=0,B=0,C=0,INH=0 |
| TC_MUX_03 | Select channel 7 | channel=7 | A=1,B=1,C=1,INH=0 |
| TC_MUX_04 | Enable/Disable | enable/disable | INH=0/1 |

---

### 5.6 Driver_DCDC

```c
/**
 * @file drv_dcdc.h
 * @brief DCDC Buck Converter Driver (Pack to Cell)
 */

#ifndef DRV_DCDC_H
#define DRV_DCDC_H

#include <stdint.h>

/**
 * @brief DCDC status
 */
typedef enum {
    DCDC_STATE_DISABLED = 0,
    DCDC_STATE_ENABLED,
    DCDC_STATE_FAULT
} dcdc_state_t;

/**
 * @brief DCDC configuration
 */
typedef struct {
    uint32_t target_voltage;     // Target output voltage (mV)
    uint32_t max_current;       // Maximum output current (mA)
    uint32_t pwm_frequency;     // PWM frequency (Hz)
    uint8_t  pwm_duty_init;    // Initial duty cycle (%)
} dcdc_config_t;

/**
 * @brief Initialize DCDC driver
 * @param config DCDC configuration
 * @return 0 on success, negative on error
 */
int drv_dcdc_init(const dcdc_config_t* config);

/**
 * @brief Enable DCDC converter
 * @return 0 on success, negative on error
 * 
 * @note Must be called after cell selection is complete
 * @note EN bit from 74HC595 must be set first
 */
int drv_dcdc_enable(void);

/**
 * @brief Disable DCDC converter
 * @return 0 on success, negative on error
 */
int drv_dcdc_disable(void);

/**
 * @brief Set DCDC output power (duty cycle)
 * @param duty Duty cycle (0-100%)
 * @return 0 on success, negative on error
 */
int drv_dcdc_set_power(uint8_t duty);

/**
 * @brief Get DCDC current state
 * @return DCDC state
 */
dcdc_state_t drv_dcdc_get_state(void);

/**
 * @brief Read DCDC feedback voltage
 * @return Voltage in mV
 */
uint32_t drv_dcdc_read_voltage(void);

/**
 * @brief Read DCDC feedback current
 * @return Current in mA
 */
int32_t drv_dcdc_read_current(void);

#endif // DRV_DCDC_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_DCDC_01 | Init | {15000mV, 2000mA, 100kHz, 25%} | PWM configured |
| TC_DCDC_02 | Enable | - | PWM starts, EN enabled |
| TC_DCDC_03 | Disable | - | PWM stops, EN disabled |
| TC_DCDC_04 | Read voltage | - | ~15000mV (±5%) |
| TC_DCDC_05 | Read current | - | Current value |

---

### 5.7 Balancing_Measure

```c
/**
 * @file blc_measure.h
 * @brief Cell Measurement Module
 */

#ifndef BLC_MEASURE_H
#define BLC_MEASURE_H

#include <stdint.h>

/**
 * @brief Cell measurement data
 */
typedef struct {
    uint16_t voltage;        // Cell voltage (mV)
    uint16_t resistance;     // Cell internal resistance (mΩ)
    int16_t  temperature;   // Cell temperature (°C x10)
    bool     valid;         // Data valid flag
} cell_data_t;

/**
 * @brief All cells data
 */
typedef struct {
    cell_data_t cells[8];   // 8 cell measurements
    uint32_t    timestamp;  // Measurement timestamp
} cells_snapshot_t;

/**
 * @brief Initialize measurement module
 * @return 0 on success, negative on error
 */
int blc_measure_init(void);

/**
 * @brief Measure all 8 cells
 * @param snapshot Output buffer for all cell data
 * @return 0 on success, negative on error
 * 
 * @note This function takes ~400ms (50ms per cell, per Excel BLC_sequence)
 */
int blc_measure_all_cells(cells_snapshot_t* snapshot);

/**
 * @brief Measure single cell
 * @param cell_index Cell index (0-7)
 * @param data Output buffer for cell data
 * @return 0 on success, negative on error
 */
int blc_measure_single_cell(uint8_t cell_index, cell_data_t* data);

/**
 * @brief Get latest measurement snapshot
 * @return Pointer to latest snapshot
 */
const cells_snapshot_t* blc_measure_get_latest(void);

#endif // BLC_MEASURE_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_MEAS_01 | Init | - | Module initialized |
| TC_MEAS_02 | Measure all cells | - | 8 cell voltages populated |
| TC_MEAS_03 | Measure cell 0 | cell=0 | voltage ~12000mV |
| TC_MEAS_04 | Get latest | - | Returns snapshot pointer |
| TC_MEAS_05 | Invalid cell | cell=8 | Return error |

---

### 5.8 Balancing_Decide

```c
/**
 * @file blc_decide.h
 * @brief Balancing Decision Module
 */

#ifndef BLC_DECIDE_H
#define BLC_DECIDE_H

#include <stdint.h>
#include "blc_measure.h"

/**
 * @brief Balancing decision result
 */
typedef struct {
    bool     should_balance;    // True if balancing needed
    uint8_t  target_cell;       // Cell to balance (0-7)
    uint16_t delta_v;          // Current ΔV (mV)
    uint16_t v_min;           // Minimum voltage (mV)
    uint16_t v_max;           // Maximum voltage (mV)
} blc_decision_t;

/**
 * @brief Balancing configuration
 */
typedef struct {
    uint16_t delta_v_threshold;    // ΔV to start balancing (mV)
    uint16_t delta_v_target;       // ΔV to stop balancing (mV)
    int16_t  temp_min;            // Minimum temperature (°C)
    int16_t  temp_max;            // Maximum temperature (°C)
} blc_config_t;

/**
 * @brief Initialize decision module
 * @param config Balancing configuration
 * @return 0 on success, negative on error
 */
int blc_decide_init(const blc_config_t* config);

/**
 * @brief Calculate balancing decision
 * @param snapshot Cell measurements
 * @param decision Output decision
 * @return 0 on success, negative on error
 */
int blc_decide_calculate(const cells_snapshot_t* snapshot, blc_decision_t* decision);

/**
 * @brief Update configuration
 * @param config New configuration
 * @return 0 on success, negative on error
 */
int blc_decide_set_config(const blc_config_t* config);

/**
 * @brief Get current configuration
 * @return Current configuration
 */
const blc_config_t* blc_decide_get_config(void);

#endif // BLC_DECIDE_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_DECIDE_01 | Init | config | Module initialized |
| TC_DECIDE_02 | No balance needed | ΔV=100mV, thresh=200mV | should_balance=false |
| TC_DECIDE_03 | Balance needed | ΔV=300mV, thresh=200mV | should_balance=true, target=Vmax |
| TC_DECIDE_04 | Update config | new_thresh=150mV | Config updated |
| TC_DECIDE_05 | Temp too high | temp=65°C | should_balance=false |

---

### 5.9 Balancing_Control

```c
/**
 * @file blc_control.h
 * @brief Balancing Control Module
 */

#ifndef BLC_CONTROL_H
#define BLC_CONTROL_H

#include <stdint.h>
#include "blc_decide.h"

/**
 * @brief Balancing state
 */
typedef enum {
    BLC_STATE_IDLE = 0,
    BLC_STATE_SELECTING,
    BLC_STATE_BALANCING,
    BLC_STATE_FAULT
} blc_state_t;

/**
 * @brief Balancing status
 */
typedef struct {
    blc_state_t state;            // Current state
    uint8_t      target_cell;     // Cell being balanced
    uint32_t     start_time;     // Balance start timestamp
    uint32_t     duration;        // Balance duration (ms)
} blc_status_t;

/**
 * @brief Initialize control module
 * @return 0 on success, negative on error
 */
int blc_control_init(void);

/**
 * @brief Start balancing for target cell
 * @param cell Cell index (0-7)
 * @return 0 on success, negative on error
 */
int blc_control_enable(uint8_t cell);

/**
 * @brief Stop balancing
 * @return 0 on success, negative on error
 */
int blc_control_disable(void);

/**
 * @brief Process balancing based on decision
 * @param decision Balancing decision
 * @return 0 on success, negative on error
 */
int blc_control_process(const blc_decision_t* decision);

/**
 * @brief Get current balancing status
 * @return Current status
 */
const blc_status_t* blc_control_get_status(void);

/**
 * @brief Emergency stop (safety)
 * @return 0 on success, negative on error
 */
int blc_control_emergency_stop(void);

#endif // BLC_CONTROL_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_CTRL_01 | Init | - | State=IDLE |
| TC_CTRL_02 | Enable balance | cell=3 | State=BALANCING, cell=3 |
| TC_CTRL_03 | Disable balance | - | State=IDLE |
| TC_CTRL_04 | Process decision | should_balance=true | Enable called |
| TC_CTRL_05 | Emergency stop | - | State=FAULT, DCDC disabled |

---

### 5.10 Safety_Monitor

```c
/**
 * @file safety.h
 * @brief Safety Monitoring Module
 */

#ifndef SAFETY_H
#define SAFETY_H

#include <stdint.h>
#include "blc_measure.h"

/**
 * @brief Safety check result
 */
typedef struct {
    bool     all_ok;              // True if all checks pass
    bool     voltage_ok;          // Cell voltages in range
    bool     temperature_ok;      // Temperatures in range
    bool     current_ok;          // Currents in range
    uint16_t v_min;              // Minimum voltage seen
    uint16_t v_max;              // Maximum voltage seen
    int16_t  t_max;             // Maximum temperature seen
    uint16_t fault_code;        // Fault code if any
} safety_result_t;

/**
 * @brief Safety limits
 */
typedef struct {
    uint16_t v_cell_min;         // Min cell voltage (mV)
    uint16_t v_cell_max;         // Max cell voltage (mV)
    int16_t  t_cell_min;         // Min cell temperature (°C)
    int16_t  t_cell_max;         // Max cell temperature (°C)
    uint32_t i_dcdc_max;         // Max DCDC current (mA)
} safety_limits_t;

/**
 * @brief Initialize safety module
 * @param limits Safety limits
 * @return 0 on success, negative on error
 */
int safety_init(const safety_limits_t* limits);

/**
 * @brief Check all safety conditions
 * @param snapshot Cell measurements
 * @param result Output result
 * @return 0 on success, negative on error
 */
int safety_check_all(const cells_snapshot_t* snapshot, safety_result_t* result);

/**
 * @brief Check if balancing is allowed
 * @return True if safe to balance
 */
bool safety_is_balancing_allowed(void);

/**
 * @brief Get last fault code
 * @return Fault code (0 if no fault)
 */
uint16_t safety_get_fault_code(void);

/**
 * @brief Clear fault
 * @return 0 on success, negative on error
 */
int safety_clear_fault(void);

#endif // SAFETY_H
```

**Test Cases:**
| Test ID | Description | Input | Expected Output |
|---------|-------------|-------|----------------|
| TC_SAFE_01 | Init | limits | Module initialized |
| TC_SAFE_02 | All OK | normal values | all_ok=true |
| TC_SAFE_03 | Under voltage | V=2400mV | voltage_ok=false |
| TC_SAFE_04 | Over temp | T=65°C | temperature_ok=false |
| TC_SAFE_05 | Get fault code | - | 0 or fault code |

---

## 6. Application Layer

### 6.1 App_Main

```c
/**
 * @file app_main.h
 * @brief Main Application Layer
 */

#ifndef APP_MAIN_H
#define APP_MAIN_H

/**
 * @brief Initialize application
 * @return 0 on success, negative on error
 */
int app_init(void);

/**
 * @brief Main application loop (called every 10ms)
 */
void app_main_loop(void);

/**
 * @brief Get system tick (ms since boot)
 * @return Tick count
 */
uint32_t app_get_tick(void);

/**
 * @brief System fault handler
 * @param fault_code Fault code
 */
void app_fault_handler(uint16_t fault_code);

#endif // APP_MAIN_H
```

### 6.2 Main Loop Pseudocode

```python
# Pseudocode for main loop
def app_main_loop():
    # Static state
    static last_tick = 0
    static measurement_count = 0
    
    current_tick = app_get_tick()
    
    # Run every 10ms
    if (current_tick - last_tick) >= 10:
        last_tick = current_tick
        
        # === MEASUREMENT PHASE ===
        cells_snapshot = blc_measure_all_cells()
        
        # === SAFETY PHASE ===
        safety_result = safety_check_all(cells_snapshot)
        
        if not safety_result.all_ok:
            blc_control_emergency_stop()
            app_fault_handler(safety_result.fault_code)
            return
        
        # === DECISION PHASE ===
        decision = blc_decide_calculate(cells_snapshot)
        
        # === CONTROL PHASE ===
        blc_control_process(decision)
        
        # === HMI UPDATE (every 100ms) ===
        if measurement_count % 10 == 0:
            hmi_update(cells_snapshot)
        
        measurement_count += 1
```

---

## 7. Unit Test Strategy

### 7.1 Test Pyramid

```
        ┌─────────────────┐
        │   Integration   │  ← End-to-end tests
        │      Tests      │    - Full balancing flow
        └────────┬────────┘    - Safety scenarios
                 │
        ┌────────┴────────┐
        │    Component    │  ← Module tests
        │      Tests      │    - blc_measure
        └────────┬────────┘    - blc_decide
                 │            - blc_control
        ┌────────┴────────┐
        │    Driver      │  ← Driver tests
        │      Tests      │    - drv_hc595
        └────────┬────────┘    - drv_dcdc
                 │            - drv_mux
        ┌────────┴────────┐
        │      HAL       │  ← HAL tests
        │      Tests      │    - hal_spi (mockable)
        └────────────────┘    - hal_adc (mockable)
```

### 7.2 Mock Strategy

```c
/**
 * @file test_mocks.h
 * @brief Mock functions for unit testing
 */

#ifndef TEST_MOCKS_H
#define TEST_MOCKS_H

// Mock SPI for testing HC595 driver
int mock_spi_transfer(const uint8_t* tx_data, uint8_t* rx_data, uint16_t len);

// Mock GPIO for testing MUX driver
void mock_gpio_set(uint8_t pin, uint8_t value);
uint8_t mock_gpio_get(uint8_t pin);

// Mock ADC for testing measurement
uint16_t mock_adc_read(uint8_t channel);

// Mock PWM for testing DCDC driver
void mock_pwm_set_duty(uint8_t timer, uint8_t ch, uint8_t duty);

#endif // TEST_MOCKS_H
```

### 7.3 Test Examples

#### Driver Test Example (drv_hc595_test.c)

```c
/**
 * @file drv_hc595_test.c
 * @brief Unit tests for 74HC595 driver
 */

#include "unity.h"
#include "drv_hc595.h"
#include "test_mocks.h"

void setUp(void) {
    mock_spi_transfer_Reset();
    mock_gpio_set_Reset();
}

void tearDown(void) {
}

// Test: Reset sets all outputs to 0
void test_hc595_reset() {
    drv_hc595_init();
    drv_hc595_reset();
    
    // Verify SPI was called with 0x00, 0x00
    TEST_ASSERT_TRUE(mock_spi_was_called_with(0x00, 0x00));
}

// Test: Select Cell 1 follows correct sequence
void test_hc595_select_cell1_sequence() {
    drv_hc595_init();
    
    // Mock delay to be instant
    mock_delay_set_instant(true);
    
    drv_hc595_select_cell(1, false, 10);
    
    // Verify sequence: Step1→Step2→Step3
    TEST_ASSERT_EQUAL(4, mock_spi_get_call_count());
    TEST_ASSERT_TRUE(mock_spi_was_called_at(0, 0x00, 0x20));  // Step1
    TEST_ASSERT_TRUE(mock_spi_was_called_at(1, 0xC0, 0x30));  // Step2
    TEST_ASSERT_TRUE(mock_spi_was_called_at(2, 0xC0, 0x38));  // Step3
}

// Test: Enable balancing adds Step4
void test_hc595_enable_balancing() {
    drv_hc595_init();
    mock_delay_set_instant(true);
    
    drv_hc595_select_cell(1, true, 10);
    
    // Verify 5 calls: Step1→Step2→Step3→Step4
    TEST_ASSERT_EQUAL(5, mock_spi_get_call_count());
    TEST_ASSERT_TRUE(mock_spi_was_called_at(3, 0xC0, 0x78));  // Step4 (EN)
}

// Test: Wrong cell type should use correct Step1 value
void test_hc595_cell2_even() {
    drv_hc595_init();
    mock_delay_set_instant(true);
    
    drv_hc595_select_cell(2, false, 10);
    
    // Cell 2 is EVEN: Step1 should be 0x10 (L_EVEN)
    TEST_ASSERT_TRUE(mock_spi_was_called_at(0, 0x00, 0x10));
}
```

#### Component Test Example (blc_decide_test.c)

```c
/**
 * @file blc_decide_test.c
 * @brief Unit tests for balancing decision
 */

#include "unity.h"
#include "blc_decide.h"
#include "blc_measure.h"

// Test fixture
blc_config_t test_config = {
    .delta_v_threshold = 200,  // 200mV
    .delta_v_target = 50,    // 50mV
    .temp_min = 0,
    .temp_max = 60
};

void setUp(void) {
    blc_decide_init(&test_config);
}

// Test: ΔV below threshold - no balance
void test_no_balance_when_delta_low() {
    cells_snapshot_t snapshot = {
        .cells = {
            { .voltage = 12000 },  // Cell 0: 12.0V
            { .voltage = 12000 },  // Cell 1: 12.0V
            { .voltage = 12000 },  // Cell 2: 12.0V
            { .voltage = 12000 },  // Cell 3: 12.0V
            { .voltage = 12000 },  // Cell 4: 12.0V
            { .voltage = 12000 },  // Cell 5: 12.0V
            { .voltage = 12000 },  // Cell 6: 12.0V
            { .voltage = 11900 },  // Cell 7: 11.9V (ΔV=100mV)
        }
    };
    
    blc_decision_t decision;
    blc_decide_calculate(&snapshot, &decision);
    
    TEST_ASSERT_FALSE(decision.should_balance);
}

// Test: ΔV above threshold - balance highest cell
void test_balance_highest_when_delta_high() {
    cells_snapshot_t snapshot = {
        .cells = {
            { .voltage = 12000 },  // Cell 0: 12.0V
            { .voltage = 12300 },  // Cell 1: 12.3V (HIGHEST)
            { .voltage = 12000 },  // Cell 2: 12.0V
            { .voltage = 12000 },  // Cell 3: 12.0V
            { .voltage = 12000 },  // Cell 4: 12.0V
            { .voltage = 12000 },  // Cell 5: 12.0V
            { .voltage = 12000 },  // Cell 6: 12.0V
            { .voltage = 11900 },  // Cell 7: 11.9V (LOWEST)
        }
    };
    
    blc_decision_t decision;
    blc_decide_calculate(&snapshot, &decision);
    
    TEST_ASSERT_TRUE(decision.should_balance);
    TEST_ASSERT_EQUAL(1, decision.target_cell);  // Cell 1
    TEST_ASSERT_EQUAL(400, decision.delta_v);    // ΔV = 400mV
}

// Test: Temperature too high - no balance
void test_no_balance_when_temp_high() {
    cells_snapshot_t snapshot = {
        .cells = {
            { .voltage = 12300, .temperature = 250 },  // Cell 0: 12.3V, 25°C
            { .voltage = 12000, .temperature = 650 },  // Cell 1: 12.0V, 65°C (TOO HOT!)
            // ...
        }
    };
    
    blc_decision_t decision;
    blc_decide_calculate(&snapshot, &decision);
    
    TEST_ASSERT_FALSE(decision.should_balance);
}
```

---

## 8. File Structure

```
PWM_stm32f103cbt6/
├── src/
│   ├── hal/
│   │   ├── hal_spi.h
│   │   ├── hal_spi.c
│   │   ├── hal_adc.h
│   │   ├── hal_adc.c
│   │   ├── hal_tim.h
│   │   └── hal_tim.c
│   ├── driver/
│   │   ├── drv_hc595.h
│   │   ├── drv_hc595.c
│   │   ├── drv_mux.h
│   │   ├── drv_mux.c
│   │   ├── drv_dcdc.h
│   │   └── drv_dcdc.c
│   ├── app/
│   │   ├── blc_measure.h
│   │   ├── blc_measure.c
│   │   ├── blc_decide.h
│   │   ├── blc_decide.c
│   │   ├── blc_control.h
│   │   ├── blc_control.c
│   │   ├── safety.h
│   │   ├── safety.c
│   │   ├── app_main.h
│   │   └── app_main.c
│   └── main.c
├── test/
│   ├── test_mocks.h
│   ├── test_mocks.c
│   ├── hal/
│   │   ├── hal_spi_test.c
│   │   ├── hal_adc_test.c
│   │   └── hal_tim_test.c
│   ├── driver/
│   │   ├── drv_hc595_test.c
│   │   ├── drv_mux_test.c
│   │   └── drv_dcdc_test.c
│   ├── app/
│   │   ├── blc_measure_test.c
│   │   ├── blc_decide_test.c
│   │   ├── blc_control_test.c
│   │   └── safety_test.c
│   └── CMakeLists.txt
└── docs/
    └── balancing/
        ├── balancing-system-architecture.md  ← THIS FILE
        ├── balancing-sequence.md
        └── balancing-software.md
```

---

## 9. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial architecture document |

---

*Document type: Solution Architecture*
*Owner: Solution Architect*
