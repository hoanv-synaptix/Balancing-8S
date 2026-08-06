# Balancing Overview - Tổng quan Cân bằng Pin

> **⚠️ CRITICAL:** Đây là phần quan trọng nhất của hệ thống BMS. Đọc kỹ trước khi động đến code balancing.

---

## 1. Tổng quan

### 1.1 Mục đích cân bằng pin

Hệ thống sử dụng **Active Balancing - Pack to Cell** để cân bằng các cell trong battery pack 8 cell (~96V).

**Nguyên lý:**
- Đo điện áp 8 cells để tìm **Vmin** (cell yếu nhất)
- Tính **ΔV** = Vmax - Vmin
- Nếu ΔV > threshold: Kích hoạt DCDC để sạc cell yếu nhất từ toàn bộ pack

### 1.2 System Architecture

```mermaid
graph TB
    subgraph "Battery Pack (~96V)"
        C1[Cell 1]
        C2[Cell 2]
        C3[Cell 3]
        C8[Cell 8]
    end

    subgraph "Control"
        MCU[STM32F103CBT6]
        HC595[74HC595 x2<br/>16-bit Shift Register]
        MUX[74LV4051<br/>8-channel MUX]
    end

    subgraph "Power Conversion"
        DCDC[DCDC Buck<br/>96V → 15V]
        BOOST[Boost Converter<br/>Cấp nguồn mạch]
    end

    subgraph "Sensors"
        ADC[ADC<br/>V_CELL, V_RC]
        NTC[NTC Sensors<br/>Temperature]
    end

    %% Control path
    MCU -->|SPI| HC595
    HC595 -->|Cell Select| C1
    HC595 -->|Cell Select| C2
    HC595 -->|Cell Select| C8

    %% Measurement path
    C1 -->|MUX| ADC
    C2 -->|MUX| ADC
    C8 -->|MUX| ADC
    ADC --> MCU
    NTC --> MCU

    %% Power path
    C1 -->|Pack Voltage| DCDC
    C2 -->|Pack Voltage| DCDC
    C8 -->|Pack Voltage| DCDC
    DCDC -->|Charging| C2
    BOOST -->|Power| MCU
```

---

## 2. Balancing Algorithm

### 2.1 Pack to Cell Algorithm

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                       PACK TO CELL - ALGORITHM                             │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  1. MEASURE:  Đo điện áp 8 cells (10ms mỗi cell)                        │
│     ┌──────────────────────────────────────────────┐                       │
│     │  V[0], V[1], V[2], V[3], V[4], V[5], V[6], V[7]  │                 │
│     └──────────────────────────────────────────────┘                       │
│                                                                              │
│  2. CALCULATE:  Tính Vmin và ΔV                                           │
│     ┌──────────────────────────────────────────────┐                       │
│     │  Vmin = min(V[])                           │                       │
│     │  Vmax = max(V[])                           │                       │
│     │  ΔV = Vmax - Vmin                          │                       │
│     └──────────────────────────────────────────────┘                       │
│                                                                              │
│  3. DECIDE:  So sánh với threshold                                        │
│     ┌──────────────────────────────────────────────┐                       │
│     │  if (ΔV > config.delta_v_threshold)        │                       │
│     │      → Enable DCDC (Pack → Cell Min)       │                       │
│     │  else                                        │                       │
│     │      → IDLE (balancing off)                 │                       │
│     └──────────────────────────────────────────────┘                       │
│                                                                              │
│  4. MONITOR:  Kiểm tra liên tục                                          │
│     ┌──────────────────────────────────────────────┐                       │
│     │  if (ΔV < config.delta_v_target)           │                       │
│     │      → Disable DCDC (balancing done)       │                       │
│     └──────────────────────────────────────────────┘                       │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 2.2 Balancing Rules

| Rule | Description |
|------|-------------|
| **1 cell at a time** | Chỉ cân bằng 1 cell tại một thời điểm |
| **Configurable threshold** | ΔV threshold có thể cấu hình |
| **Cell priority** | Cell có V cao nhất được chọn (để xả năng lượng) |
| **Temperature check** | NTC monitoring trước khi enable balancing |

---

## 3. DCDC và BOOST

### 3.1 DCDC Buck Converter

| Parameter | Value |
|-----------|-------|
| **Chức năng** | Hạ áp từ Pack (~96V) xuống (~15V) để sạc cho cell yếu nhất |
| **Điều khiển** | PWM từ MCU (PA8, PA11) |
| **Frequency** | 100kHz (phase-shifted) |
| **Duty cycle** | 25% (hiện tại hardcoded) |
| **Enable** | Qua EN bit trong 74HC595 (b5) |

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                           DCDC BUCK CONVERTER                              │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│     ┌───────────────────────────────────────────┐                          │
│     │          BATTERY PACK (~96V)              │                          │
│     │    Cell1 + Cell2 + ... + Cell8            │                          │
│     └─────────────────────┬─────────────────────┘                          │
│                           │                                                  │
│                           ▼                                                  │
│                    ┌──────────────┐                                        │
│                    │   DCDC BUCK  │ ◄── PWM (PA8/PA11)                     │
│                    │  96V → ~15V  │                                        │
│                    └───────┬──────┘                                        │
│                            │                                                │
│                            ▼                                                │
│     ┌───────────────────────────────────────────┐                          │
│     │          CELL MIN (yếu nhất)              │                          │
│     │              ~11-12V                       │                          │
│     │       ◄── Được SẠC thêm năng lượng       │                          │
│     └───────────────────────────────────────────┘                          │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 3.2 BOOST Converter

| Parameter | Value |
|-----------|-------|
| **Chức năng** | Cấp nguồn cho mạch (không phải để cân bằng) |
| **Điều khiển** | PWM từ MCU (PB7) |
| **Output** | +20V (power rail) |

---

## 4. Measurement Flow

### 4.1 Đo 8 cells

```mermaid
graph TD
    START([Start]) --> INIT[Init ADC, SPI]

    MEASURE[Measure Cell] --> STEP1[Step1: L bit=1<br/>10ms]
    STEP1 --> STEP2[Step2: H bits + Cell<br/>10ms]
    STEP2 --> STEP3[Step3: Read V_CELL<br/>10ms]
    STEP3 --> SAVE[Save V[i], V_RC[i]]
    SAVE --> CHECK{i < 8?}

    CHECK -->|Yes| INC[i++]
    INC --> MEASURE
    CHECK -->|No| CALC[Calculate ΔV, Vmin]

    CALC --> DONE([Done 8 cells])
```

### 4.2 Chi tiết 74HC595 Sequence

Xem [balancing-sequence.md](balancing-sequence.md) để biết chi tiết:
- **ODD cells (1,3,5,7)**: L_ODD → H_EVEN → H_ODD → EN
- **EVEN cells (2,4,6,8)**: L_EVEN → H_EVEN → H_ODD → EN

---

## 5. Safety Considerations

### 5.1 Safety Rules

| Rule | Implementation | Rationale |
|------|---------------|----------|
| **Safety OFF on Boot** | `boot_safety_force_outputs_off()` | Prevents accidental activation |
| **Hardware Bias** | Gate pulled to inactive | MOSFET OFF when MCU reset |
| **Temperature Monitoring** | NTC check trước khi balancing | Prevent overheating |
| **EN sequence** | L → H → EN | Đúng thứ tự để tránh xung đột |

### 5.2 Fail-Safe Behaviors

| Condition | Action |
|-----------|--------|
| NTC > 60°C | Disable balancing |
| Cell V < 2.5V | Stop balancing |
| Watchdog timeout | System reset |
| MCU fault | Hardware failsafe activates |

---

## 6. ADC Configuration

### 6.1 ADC Channels

| ADC Channel | Signal | Purpose | Sample Rate |
|-------------|--------|---------|-------------|
| ADC1_IN8 (PB0) | V_CELL | Cell voltage | 10ms |
| ADC1_IN9 (PB1) | V_RC | Cell resistance | 10ms |
| ADC1_IN6 (PA6) | V_DCDC | DCDC voltage | 100µs |
| ADC2_IN7 (PA7) | I_DCDC | DCDC current | 6.25µs |
| ADC1_IN4 (PA4) | NTC_OB | On-board NTC | 100ms |
| ADC1_IN5 (PA5) | NTC_EX | External NTC (8ch) | 100ms |

### 6.2 Sample Times

| ADC | Sample Time |
|-----|-------------|
| ADC1 | 30µs |
| ADC2 | 5µs |

---

## 7. PWM Configuration

### 7.1 PWM Outputs

| PWM | Pin | Timer | Channel | Function |
|-----|-----|-------|---------|----------|
| DCDC PWM A | PA8 | TIM1 | CH1 | DCDC converter control |
| DCDC PWM B | PA11 | TIM1 | CH4 | DCDC converter control |
| BOOST PWM | PB7 | TIM4 | CH2 | Boost converter control |

### 7.2 PWM Parameters

| Parameter | Value |
|-----------|-------|
| Frequency | 100kHz |
| Duty Cycle | 25% (hiện tại hardcoded) |
| Phase Shift | 45° per channel (8 channels) |

---

## 8. Configuration Parameters

### 8.1 Balancing Settings (có thể cấu hình)

| Parameter | Description | Default |
|-----------|-------------|---------|
| delta_v_threshold | ΔV để bắt đầu cân bằng (mV) | Configurable |
| delta_v_target | ΔV để dừng cân bằng (mV) | Configurable |
| balance_current | Dòng cân bằng target (mA) | Configurable |
| overtemp_limit | Nhiệt độ giới hạn (°C) | 60°C |

---

## 9. Related Documents

| Document | Description |
|----------|-------------|
| [Balancing Sequence](balancing-sequence.md) | **CRITICAL:** 74HC595 sequence chi tiết |
| [Balancing Software](balancing-software.md) | Implementation firmware |
| [Safety Rules](../06-safety/safety-rules.md) | Safety requirements |
| [ADC Configuration](../03-hardware/adc-configuration.md) | ADC setup chi tiết |
| [PWM Configuration](../03-hardware/pwm-configuration.md) | PWM setup chi tiết |

---

## 10. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial document |
| 1.1 | 2026-07-01 | SA | Added Pack-to-Cell, DCDC/BOOST explanation |

---

*Document type: Solution Architecture - Core Feature*
*Owner: Solution Architect*
