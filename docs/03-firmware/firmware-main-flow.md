# Firmware Main Flow

> **Source: Excel specs + docs → làm nền tảng implementation**
> **Excel = Source of Truth. Docs mô tả. Code tuân thủ docs.**

---

## 1. Timing Reference

**Nguồn: Excel TaiLieu.xlsx**

| Operation | Timing | Sheet |
|-----------|--------|-------|
| HC595 Step delay | 10ms | BLC_sequence |
| V_CELL sample rate | 10ms | Cell_V & Cell_VR |
| V_RC sample rate | 10ms | Cell_V & Cell_VR |
| ADC1 sample time | 30µs | ADC |
| ADC2 sample time | 5µs | ADC |
| DCDC V sample | 100µs | DCDC V&I |
| DCDC I sample | 6.25µs | DCDC V&I |

---

## 2. Hardware Components

| Component | Interface | Purpose |
|-----------|-----------|---------|
| 74HC595 x2 | SPI1 | Cell selection (MUX) + Balancing EN |
| 74LV4051 MUX | GPIO (A,B,C) | 8-channel analog MUX |
| ADC1 | PB0, PB1, PA4, PA5, PA6 | V_CELL, V_RC, NTC_OB, NTC_EX, V_DCDC |
| ADC2 | PA7 | I_DCDC |
| TIM1 | PA8, PA11 | DCDC PWM (100kHz phase-shifted) |
| TIM4 | PB7 | BOOST PWM |
| UART2 | PA2, PA3 | DWIN HMI (RS485) |
| UART1 | PA9, PA10 | ESP32 Gateway |

---

## 3. System State Machine

```mermaid
stateDiagram-v2
    [*] --> INIT : Power On
    INIT --> STANDBY : Init Complete
    STANDBY --> MEASURING : Start Measure
    MEASURING --> DECIDING : Measure Done
    DECIDING --> STANDBY : No Balance Needed
    DECIDING --> BALANCING : ΔV > Threshold
    BALANCING --> STANDBY : Balance Done
    BALANCING --> FAULT : Safety Error
    STANDBY --> FAULT : Safety Error
    FAULT --> STANDBY : Fault Clear
    INIT --> FAULT : Init Error
    STANDBY --> [*] : Power Off
    BALANCING --> [*] : Power Off
    FAULT --> [*] : Power Off
```

| State | Description |
|-------|-------------|
| INIT | System initialization |
| STANDBY | Idle, monitoring only |
| MEASURING | Scanning 8 cells (~400ms) |
| DECIDING | Processing, calculate ΔV |
| BALANCING | Active balancing |
| FAULT | Error detected |

---

## 4. Power On Sequence

```mermaid
flowchart TD
    subgraph Bootloader["BOOTLOADER (16KB)"]
        B1[Verify app integrity]
        B2{CRC/SHA256 OK?}
        B3[Stay in bootloader]
        B4[Jump to App]
        B1 --> B2 -->|Yes| B4
        B2 -->|No| B3
    end

    subgraph Init["APP INIT"]
        I1[Init GPIO]
        I2[Init SPI1 - HC595]
        I3[Init ADC1 + ADC2]
        I4[Init TIM1 - DCDC PWM]
        I5[Init TIM4 - BOOST PWM]
        I6[Init UART2 - DWIN HMI]
        I7[Init UART1 - ESP32]
        I8[HC595 Write IDLE]
        I9[Load config from flash]
        I10[Init HMI startup screen]
        I11[Init Watchdog IWDG]
        I12[Start main loop]
    end

    B4 --> I1 --> I2 --> I3 --> I4 --> I5 --> I6 --> I7 --> I8 --> I9 --> I10 --> I11 --> I12
```

**Hardware Safety on Boot:**
- MOSFET gate pulled to inactive (hardware bias)
- EN bit = 0 (balancing disabled)
- All 74HC595 outputs disabled (/OE = 1)
- PWM outputs = 0% duty

---

## 5. Main Loop Architecture

```mermaid
flowchart TD
    TICK10["10ms Tick<br/>(TIM6 Interrupt)"]
    
    subgraph Main["MAIN LOOP (Free-running)"]
        M1{g_tick_10ms?}
        M2[adc_scan_8cells<br/>~400ms blocking]
        M3[adc_avg_push_sample]
        M4{g_tick_100ms?}
        M5[adc_avg_compute]
        M6[bms_calculate_derived]
        M7[hmi_update]
        M8{g_tick_1s?}
        M9[safety_check_all]
        M10[balancing_decide]
        M11[telemetry_send_esp32]
        M12[process_uart_commands]
        M13[process_hmi_commands]
        M14[watchdog_feed]
    end

    TICK10 -->|Set flag| M1
    M1 -->|Yes| M2 --> M3
    M3 --> M1
    M1 -->|No| M4
    M4 -->|Yes| M5 --> M6 --> M7
    M7 --> M8
    M4 -->|No| M8
    M8 -->|Yes| M9 --> M10 --> M11
    M8 -->|No| M12 --> M13 --> M14 --> M1
```

| Tick | Function | Duration |
|------|----------|----------|
| 10ms | adc_scan_8cells() | ~400ms (blocking) |
| 100ms | avg_compute, derive_calc, hmi_update | ~10ms |
| 1s | safety_check, balancing_decide, telemetry | ~5ms |
| Always | uart/hmi commands, watchdog | ~1ms |

---

## 6. Measurement Flow - Scan 8 Cells

```mermaid
flowchart TD
    START[Start scan_8cells]
    STOP_DCDC[dcdc_voltage_stop<br/>Stop DMA to avoid conflict]
    
    LOOP{i < 8?}
    EVEN{cell even?}
    S1["Step1: L_EVEN/L_ODD = 1<br/>hc595_spi_write()<br/>HAL_Delay(10)"]
    S2["Step2: H_EVEN = 1<br/>hc595_spi_write()<br/>HAL_Delay(10)"]
    S3["Step3: H_ODD = 1<br/>hc595_spi_write()<br/>HAL_Delay(10)"]
    S4["Step4: Routing done<br/>hc595_spi_write()<br/>HAL_Delay(10)"]
    SETTLE["V_CELL settle<br/>HAL_Delay(10)"]
    READ[Read ADC1<br/>V_CELL, V_RC, NTC]
    DISABLE_MUX[hc595_output_enable(false)<br/>MUX_nEN = 1]
    INC[i++]
    RESUME_DCDC[dcdc_voltage_start<br/>Resume DMA]
    END[Done]
    
    START --> STOP_DCDC --> LOOP
    LOOP -->|Yes| EVEN
    EVEN -->|Yes| S1
    EVEN -->|No| S1
    S1 --> S2 --> S3 --> S4 --> SETTLE --> READ --> DISABLE_MUX --> INC --> LOOP
    LOOP -->|No| RESUME_DCDC --> END
```

**Per cell timing:**
- Step1-4: 4 × 10ms = 40ms
- V_CELL settle: 10ms
- ADC read: ~90µs (3 channels × 30µs)
- **Total per cell: 50ms**

**Total scan 8 cells: 400ms**

---

## 7. HC595 Sequence - 4 Steps

### 7.1 Bit Mapping (from Excel BLC_sequence)

```mermaid
flowchart LR
    subgraph HC595_1["74HC595 #1 (Byte1)"]
        B15["b15<br/>Cell7"]
        B14["b14<br/>Cell6"]
        B13["b13<br/>Cell5"]
        B12["b12<br/>Cell4"]
        B11["b11<br/>Cell3"]
        B10["b10<br/>Cell2"]
        B9["b9<br/>Cell1"]
        B8["b8<br/>Cell0"]
    end
    
    subgraph HC595_2["74HC595 #2 (Byte2)"]
        C7["b7<br/>x"]
        C6["b6<br/>x"]
        C5["b5<br/>EN"]
        C4["b4<br/>H_ODD"]
        C3["b3<br/>H_EVEN"]
        C2["b2<br/>L_ODD"]
        C1["b1<br/>L_EVEN"]
        C0["b0<br/>Cell8"]
    end

    style C5 fill:#ff6b6b
    style C4 fill:#feca57
    style C3 fill:#feca57
    style C2 fill:#48dbfb
    style C1 fill:#48dbfb
```

### 7.2 Sequence States

| State | ODD Byte2 | EVEN Byte2 | Action | Delay |
|-------|-----------|------------|--------|-------|
| IDLE | 0x00 | 0x00 | All OFF | - |
| Step1 | 0x20 | 0x10 | L_ODD/L_EVEN = 1 | 10ms |
| Step2 | 0x30 | 0x30 | + H_EVEN | 10ms |
| Step3 | 0x38 | 0x38 | + H_ODD | 10ms |
| Step4 | 0x78 | 0x78 | + EN | 10ms |

```mermaid
sequenceDiagram
    participant MCU
    participant HC595
    
    Note over MCU,HC595: ODD Cell (1,3,5,7)
    MCU->>HC595: Step1: Byte2=0x20 (L_ODD=1)
    Note over MCU: 10ms delay
    MCU->>HC595: Step2: Byte2=0x30 (+H_EVEN)
    Note over MCU: 10ms delay
    MCU->>HC595: Step3: Byte2=0x38 (+H_ODD)
    Note over MCU: 10ms delay - V_CELL readable here
    MCU->>HC595: Step4: Byte2=0x78 (+EN)
    Note over MCU: 10ms delay - EN=1 for Balance
    
    Note over MCU,HC595: EVEN Cell (0,2,4,6)
    MCU->>HC595: Step1: Byte2=0x10 (L_EVEN=1)
    Note over MCU: 10ms delay
    MCU->>HC595: Step2: Byte2=0x30 (+H_EVEN)
    Note over MCU: 10ms delay
    MCU->>HC595: Step3: Byte2=0x38 (+H_ODD)
    Note over MCU: 10ms delay - V_CELL readable here
    MCU->>HC595: Step4: Byte2=0x78 (+EN)
    Note over MCU: 10ms delay - EN=1 for Balance
```

### 7.3 Critical Rules

```mermaid
flowchart TD
    R1["⚠️ L → H_EVEN → H_ODD → EN<br/>Không skip bước nào"]
    R2["⚠️ Mỗi step = 10ms"]
    R3["⚠️ V_CELL readable tại Step3"]
    R4["⚠️ EN=1 (Step4) ≠ auto balancing<br/>Decision riêng sau measure"]
```

---

## 8. Data Processing - 100ms Tick

```mermaid
flowchart TD
    subgraph Compute["ADC AVG + DERIVED"]
        A1[adc_avg_compute<br/>10 samples = 100ms window]
        A2[Convert raw → mV<br/>cell_voltage = raw × 806/100]
        A3[Convert raw → temp<br/>ntc_adc_to_temp()]
        A4[Calculate pack<br/>Σ cell_voltage_mv]
        A5[Find Vmin, Vmax<br/>ΔV = Vmax - Vmin]
        A6[Read DCDC V/I<br/>from DMA]
    end
    
    A1 --> A2 --> A3 --> A4 --> A5 --> A6
```

---

## 9. Safety Check - 1s Tick

```mermaid
flowchart TD
    START[Start safety_check]
    
    OV{cell_voltage_max<br/>> overvoltage?}
    UV{cell_voltage_min<br/>< undervoltage?}
    OT{cell_temp_max<br/>> overtemp?}
    BOT{board_temp<br/>>> overtemp?}
    OC{dcdc_current<br/>>> overcurrent?}
    
    ANY{Any fault?}
    
    FAULT[Set fault_flags<br/>state = FAULT]
    EMERGENCY[Emergency Stop:<br/>hc595_set_balancing(0)<br/>hc595_set_balancing_en(false)<br/>phase_pwm_stop()<br/>chg_pump_stop()]
    LOG[Log fault<br/>Alert HMI]
    
    OK[Clear faults<br/>state = IDLE]
    
    START --> OV -->|No| UV -->|No| OT -->|No| BOT -->|No| OC -->|No| ANY
    OV -->|Yes| ANY
    UV -->|Yes| ANY
    OT -->|Yes| ANY
    BOT -->|Yes| ANY
    OC -->|Yes| ANY
    ANY -->|Yes| FAULT --> EMERGENCY --> LOG
    ANY -->|No| OK
```

### Safety Thresholds

| Parameter | Default | Unit |
|-----------|---------|------|
| Over-voltage | 4300 | mV |
| Under-voltage | 2500 | mV |
| Over-temp | 60 | °C |
| Over-current | Configurable | mA |

---

## 10. Balancing Decision - 1s Tick

### 10.1 Decision Flow

```mermaid
flowchart TD
    START[Start balancing_decide]
    CHECK_DEL{diff > threshold?}
    
    AVG[avg = pack/8]
    LOOP{i < 8?}
    COND{cell > avg<br/>AND enabled?}
    MASK[balance_mask<br/>|= cell bit]
    ANYMASK{balance_mask<br/>!= 0?}
    
    ENABLE[state = BALANCING<br/>balancing_channels = mask<br/>hc595_set_balancing(mask)<br/>hc595_set_balancing_en(true)<br/>chg_pump_start()<br/>phase_pwm_start()]
    
    DISABLE_ALL[balancing_disable_all]
    
    START --> CHECK_DEL
    CHECK_DEL -->|No| DISABLE_ALL
    CHECK_DEL -->|Yes| AVG --> LOOP
    LOOP -->|Yes| COND
    LOOP -->|No| ANYMASK
    COND -->|Yes| MASK --> LOOP
    COND -->|No| LOOP
    MASK -.-> ANYMASK
    ANYMASK -->|Yes| ENABLE
    ANYMASK -->|No| DISABLE_ALL
```

### 10.2 Critical Distinction

```mermaid
flowchart LR
    subgraph HC595["HC595 4-Step Sequence"]
        H1[Step1: L bit]
        H2[Step2: H_EVEN]
        H3[Step3: H_ODD]
        H4[Step4: EN]
        H1 --> H2 --> H3 --> H4
    end
    
    subgraph Measure["= MEASUREMENT"]
        M1[Route MUX]
        M2[Read V_CELL]
        M3[Save data]
    end
    
    subgraph Balance["= BALANCING ENABLE"]
        B1[ΔV > threshold?]
        B2[Set cell mask]
        B3[EN = 1]
        B4[DCDC_Start]
        B1 --> B2 --> B3 --> B4
    end
    
    HC595 --> Measure
    Measure -.-> B1
    
    style H1 fill:#e0e0e0
    style H2 fill:#e0e0e0
    style H3 fill:#e0e0e0
    style H4 fill:#ffcccc
    style Measure fill:#d4edda
    style Balance fill:#fff3cd
```

**HC595 sequence = Measurement only, NOT balancing enable**

---

## 11. Balancing Monitor - ~10ms Tick (when active)

```mermaid
flowchart TD
    VMIN{Vmin >= target?}
    DVOLT{dcdc_voltage<br/>> overvolt?}
    DCURR{dcdc_current<br/>>> overcurrent?}
    TEMP{any temp<br/>>> overtemp?}
    
    DONE[balancing_done<br/>balancing_disable_all<br/>state = IDLE]
    ADJ[pwm_adjust_duty]
    FAULT[emergency_stop<br/>state = FAULT]
    
    VMIN -->|Yes| DONE
    VMIN -->|No| DVOLT -->|No| DCURR -->|No| TEMP -->|No| NEXT
    DVOLT -->|Yes| ADJ --> TEMP
    DCURR -->|Yes| ADJ
    TEMP -->|Yes| FAULT
    NEXT[Next tick ~10ms]
```

---

## 12. HMI Update - 100ms Tick

```mermaid
flowchart LR
    subgraph Send["Send to DWIN (RS485)"]
        VP1["VP 0x1000-0x100F<br/>Overview"]
        VP2["VP 0x1101-0x1108<br/>Cell Voltages"]
        VP3["VP 0x1201-0x1208<br/>Cell Temps"]
        VP4["VP 0x1301-0x1308<br/>Cell Resistances"]
        FRAME["Frame: 5A A5 [len] 82 [VP_H] [VP_L] [data...]"]
    end
    
    DATA1["diff_mv, dcdc_I<br/>max_idx, max_temp"]
    DATA2["cell_voltage_mv[i]<br/>Scale x100"]
    DATA3["cell_temp_x10[i]<br/>Scale x10"]
    DATA4["cell_resistance_mohm[i]"]
    
    DATA1 --> VP1
    DATA2 --> VP2
    DATA3 --> VP3
    DATA4 --> VP4
    VP1 --> FRAME
    VP2 --> FRAME
    VP3 --> FRAME
    VP4 --> FRAME
```

---

## 13. Telemetry to ESP32 - 1s Tick

```mermaid
sequenceDiagram
    participant STM32
    participant ESP32
    
    Note over STM32,ESP32: UART1 @ 115200 N81
    STM32->>ESP32: 0x55 0xAA | CMD=0x01 | LEN | DATA | CRC8
    
    Note over STM32: DATA (56 bytes):
    Note over STM32: - cell_voltages[8] (16B)
    Note over STM32: - cell_temps[8] (16B)
    Note over STM32: - cell_resistance[8] (16B)
    Note over STM32: - pack_voltage (2B)
    Note over STM32: - dcdc_voltage (2B)
    Note over STM32: - dcdc_current (2B)
    Note over STM32: - balance_channels (1B)
    Note over STM32: - status (1B)
```

---

## 14. UART Commands

```mermaid
flowchart TD
    RX[Receive UART1]
    PARSE{Command?}
    
    CMD_STATUS[CMD_GET_STATUS 0x20<br/>Reply: state, faults]
    CMD_CONFIG[CMD_SET_CONFIG 0x02<br/>Update settings<br/>Save to flash]
    CMD_OTA[CMD_OTA_START 0x10<br/>Reply: NACK<br/>(app doesn't handle OTA)]
    
    RX --> PARSE
    PARSE -->|0x20| CMD_STATUS
    PARSE -->|0x02| CMD_CONFIG
    PARSE -->|0x10| CMD_OTA
```

---

## 15. Timing Summary

```mermaid
gantt
    title Firmware Timing
    dateFormat X
    axisFormat %sms
    
    section 10ms tick
    adc_scan_8cells (blocking)   :scan, 0, 400ms
    
    section 100ms tick
    avg_compute + derive_calc     :comp, 0, 10ms
    hmi_update                    :hmi, 10, 20ms
    
    section 1s tick
    safety_check                  :safe, 0, 5ms
    balancing_decide              :bal, 5, 10ms
    telemetry_send                 :tele, 10, 15ms
```

| Operation | Time |
|-----------|------|
| Per cell measure | 50ms (4×10ms + 10ms) |
| Scan 8 cells | 400ms |
| Compute + derive | ~10ms |
| Safety check | ~5ms |
| HMI update | ~10ms |

---

## 16. Module APIs

### ADC Manager

```c
void adc_init(void);
void adc_scan_8cells(void);           // Blocking ~400ms
void adc_avg_push_sample(void);        // 10ms tick
void adc_avg_compute(void);            // 100ms tick
```

### HC595 Driver

```c
void hc595_init(void);
void hc595_select_cell_mux(uint8_t cell, bool even_cell);  // 4 steps × 10ms
void hc595_set_balancing(uint8_t cell_mask);
void hc595_set_balancing_en(bool enable);
void hc595_output_enable(bool enable);
void hc595_idle(void);
```

### DCDC Driver

```c
void DCDC_Init(const dcdc_config_t* config);
hal_status_t DCDC_Start(void);
hal_status_t DCDC_Stop(void);
hal_status_t DCDC_ReadVoltage(uint32_t* voltage);
hal_status_t DCDC_ReadCurrent(int32_t* current);
bool DCDC_CheckFault(void);
```

### Balancing Manager

```c
void balancing_decide(void);           // 1s tick
void balancing_monitor(void);          // ~10ms when active
void balancing_disable_all(void);
```

### Safety Monitor

```c
void safety_check_all(void);           // 1s tick
bool safety_check_cell_voltage(uint16_t v_mv);
bool safety_check_temperature(int16_t t_c);
bool safety_check_dcdc_current(int32_t i_ma);
```

---

## 17. Revision History

| Version | Date | Changes |
|---------|------|---------|
| 1.0 | 2026-07-01 | Initial document |
| 1.1 | 2026-07-01 | Convert to Mermaid diagrams |
