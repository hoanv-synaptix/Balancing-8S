# Balancing System - Lưu đồ thuật toán

> **Tài liệu cho tất cả mọi người** | Version: 1.1 | Date: 2026-07-01

---

## 0. Nguyên lý Pack to Cell

### 0.1 Mục đích

Cân bằng pin **Pack to Cell** là phương pháp sạc năng lượng từ **toàn bộ pack** vào **cell có điện áp thấp nhất (Vmin)** để đưa tất cả các cell về cùng mức voltage.

### 0.2 Nguyên lý hoạt động

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                         PACK TO CELL                                      │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│     Pack (~96V) = Cell1 + Cell2 + ... + Cell8                              │
│                                                                              │
│     Ví dụ:                                                                   │
│     Cell 1: 12.6V ████████████████  ← Cao                               │
│     Cell 2: 12.4V ██████████████░░                                        │
│     Cell 3: 12.2V █████████████░░░                                        │
│     Cell 4: 11.8V ██████████░░░░░░░  ← Thấp nhất (Vmin)              │
│     Cell 5: 12.0V ███████████░░░░░                                        │
│     Cell 6: 12.3V ████████████░░░                                        │
│     Cell 7: 12.1V ███████████░░░░░                                        │
│     Cell 8: 12.5V ██████████████░░                                        │
│                                                                              │
│     ΔV = Vmax - Vmin = 12.6V - 11.8V = 0.8V                              │
│                                                                              │
│     → Nếu ΔV > threshold: Cân bằng                                         │
│     → DCDC hạ 96V → 15V → Sạc cho Cell 4 (Vmin)                            │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 0.3 DCDC Buck Converter

| Thông số | Giá trị |
|-----------|----------|
| Input | Pack voltage (~96V) |
| Output | ~15V (sạc cho cell) |
| Điều khiển | PWM từ MCU |
| Enable | Qua EN bit trong 74HC595 |

---

## 1. Tổng quan hệ thống

### 1.1 Sơ đồ khối hệ thống

```mermaid
graph TB
    subgraph "SENSORS"
        NTC[NTC Temperature<br/>8 Channels]
        CELL[Cell Voltages<br/>8 Cells]
    end

    subgraph "MCU"
        MEAS[Measurement]
        DECIDE[Decision]
        CONTROL[Control]
        SAFETY[Safety Monitor]
    end

    subgraph "ACTUATORS"
        HC595[74HC595<br/>Cell Selection]
        MUX[74LV4051<br/>NTC MUX]
        DCDC[DCDC Buck<br/>Pack → Cell]
        BOOST[Boost<br/>Power]
    end

    NTC --> MEAS
    CELL --> MEAS
    MEAS --> DECIDE
    DECIDE --> SAFETY
    SAFETY --> CONTROL
    CONTROL --> HC595
    CONTROL --> MUX
    CONTROL --> DCDC
    CONTROL --> BOOST
```

### 1.2 Hardware Architecture

```mermaid
graph LR
    subgraph "Battery Pack"
        C1[Cell 1]
        C2[Cell 2]
        C8[Cell 8]
    end

    subgraph "MCU STM32F103"
        ADC[ADC]
        PWM[PWM]
        SPI[SPI1]
    end

    subgraph "74HC595 x2"
        HC1[HC595 #1<br/>Cell Selection]
        HC2[HC595 #2<br/>Control]
    end

    subgraph "74LV4051"
        MUX[MUX<br/>8→1]
    end

    subgraph "Power Stage"
        SW[Switch 15V]
        DC[DCDC Buck<br/>96V→15V]
        BT[Boost<br/>20V]
    end

    C1 -->|Pack V| DC
    C2 -->|Pack V| DC
    C8 -->|Pack V| DC

    SPI --> HC1
    HC1 --> HC2
    HC2 -->|ENA| SW
    HC2 -->|A,B,C| MUX

    MUX -->|Cell V| ADC
    MUX -->|NTC| ADC
    DC -->|15V| SW
    SW -->|15V| MUX
    PWM -->|PWM| DC
    BT -->|20V| MCU
```

---

## 2. Main Flow - Luồng chính

### 2.1 Main Loop

```mermaid
flowchart TD
    START([Start]) --> INIT[System Init<br/>GPIO, SPI, ADC, TIM, PWM]
    INIT --> SAF_INIT[Safety Init<br/>Load limits]
    SAF_INIT --> WAIT_BOOT[Wait boot<br/>complete]

    WAIT_BOOT --> MAIN_LOOP{10ms<br/>Tick?}

    MAIN_LOOP -->|Yes| MEASURE[Measure<br/>8 Cells]
    MAIN_LOOP -->|No| WAIT_BOOT

    MEASURE --> CHECK_SAF{Safety<br/>OK?}

    CHECK_SAF -->|No| FAULT[Fault<br/>Handler]
    FAULT --> LOG_ERR[Log Error<br/>Alert HMI]
    LOG_ERR --> WAIT_BOOT

    CHECK_SAF -->|Yes| DECIDE[Calculate<br/>ΔV, Vmin]

    DECIDE --> CHECK_BAL{Need<br/>Balance?}

    CHECK_BAL -->|No| DISABLE[Disable<br/>Balancing]
    DISABLE --> UPDATE_HMI[Update<br/>HMI Display]
    UPDATE_HMI --> WAIT_BOOT

    CHECK_BAL -->|Yes| SELECT[Select Cell = Vmin<br/>Cell thấp nhất]
    SELECT --> ENABLE[Enable DCDC<br/>Pack → Cell Vmin<br/>Sạc cho cell yếu]
    ENABLE --> MONITOR[Monitor<br/>Vmin tăng dần]

    MONITOR --> CHECK_DONE{Done?}

    CHECK_DONE -->|No| MONITOR
    CHECK_DONE -->|Yes| STOP[Stop<br/>Balancing]
    STOP --> UPDATE_HMI
```

---

## 3. Measurement Flow - Luồng đo

### 3.1 Measure All Cells

```mermaid
flowchart TD
    START_MEAS([Start Measure]) --> INIT_LOOP[Init i = 0]

    INIT_LOOP --> LOOP_START{i < 8?}

    LOOP_START -->|Yes| SELECT_CELL[Select Cell i<br/>HC595 Sequence]

    SELECT_CELL --> WAIT_STEP1[Wait 10ms<br/>Step 1: L_EVEN/L_ODD]
    WAIT_STEP1 --> WAIT_STEP2[Wait 10ms<br/>Step 2: H_EVEN]
    WAIT_STEP2 --> WAIT_STEP3[Wait 10ms<br/>Step 3: H_ODD]
    WAIT_STEP3 --> WAIT_STEP4[Wait 10ms<br/>Step 4: Routing done]
    WAIT_STEP4 --> SETTLE[Wait 10ms<br/>V_CELL settle]

    SETTLE --> READ_ADC[Read ADC<br/>V_CELL, NTC]

    READ_ADC --> SAVE_DATA[Save V[i]<br/>Save NTC[i]]

    SAVE_DATA --> INC[Inc i++]
    INC --> LOOP_START

    LOOP_START -->|No| CALC[Calculate<br/>Vmin, Vmax, ΔV]

    CALC --> CALC_R[Calculate<br/>Resistance]

    CALC_R --> END_MEAS([Done<br/>Return Data])
```

### 3.2 HC595 Sequence Detail

```mermaid
flowchart TD
    START_SEQ([Start Sequence]) --> GET_TYPE{Cell<br/>Type?}

    GET_TYPE -->|ODD 1,3,5,7| STEP1_ODD[Step 1: L_ODD = 1<br/>Byte2 = 0x20]
    GET_TYPE -->|EVEN 0,2,4,6| STEP1_EVEN[Step 1: L_EVEN = 1<br/>Byte2 = 0x10]

    STEP1_ODD --> DELAY1[Delay 10ms]
    STEP1_EVEN --> DELAY1

    DELAY1 --> STEP2_ODD[Step 2: +H_EVEN + Cell<br/>Byte1 = Cell mask<br/>Byte2 = 0x30]

    STEP2_ODD --> DELAY2[Delay 10ms]
    DELAY2 --> STEP3[Step 3: +H_ODD<br/>Byte2 = 0x38]

    STEP3 --> DELAY3[Delay 10ms]

    DELAY3 --> CHECK_EN{Need<br/>Balance?}

    CHECK_EN -->|No| END_SEQ([Done<br/>V_CELL readable])

    CHECK_EN -->|Yes| STEP4[Step 4: +EN<br/>Byte2 = 0x78<br/>DCDC Enabled]

    STEP4 --> END_SEQ
```

---

## 4. HC595 Sequence - Chi tiết bit

### 4.1 Bit Mapping

```mermaid
flowchart LR
    subgraph "74HC595 #1 (Byte 1)"
        B15[Q7<br/>Cell 7]
        B14[Q6<br/>Cell 6]
        B13[Q5<br/>Cell 5]
        B12[Q4<br/>Cell 4]
        B11[Q3<br/>Cell 3]
        B10[Q2<br/>Cell 2]
        B9[Q1<br/>Cell 1]
        B8[Q0<br/>Cell 0]
    end

    subgraph "74HC595 #2 (Byte 2)"
        C7[Q7<br/>x]
        C6[Q6<br/>x]
        C5[Q5<br/>EN]
        C4[Q4<br/>H_ODD]
        C3[Q3<br/>H_EVEN]
        C2[Q2<br/>L_ODD]
        C1[Q1<br/>L_EVEN]
        C0[Q0<br/>Cell8]
    end

    style C5 fill:#ff6b6b
    style C4 fill:#feca57
    style C3 fill:#feca57
    style C2 fill:#48dbfb
    style C1 fill:#48dbfb
```

### 4.2 Sequence Table

```mermaid
flowchart LR
    subgraph "CELL 1 (ODD) - Cells 1,3,5,7"
        S1_1["Step 1: L_ODD = 1<br/>Byte2 = 0x20"]
        S2_1["Step 2: +H_EVEN + Cell1<br/>Byte1 = 0xC0, Byte2 = 0x30"]
        S3_1["Step 3: +H_ODD<br/>Byte1 = 0xC0, Byte2 = 0x38"]
        S4_1["Step 4: +EN<br/>Byte2 = 0x78"]
    end

    subgraph "CELL 2 (EVEN) - Cells 0,2,4,6"
        S1_2["Step 1: L_EVEN = 1<br/>Byte2 = 0x10"]
        S2_2["Step 2: +H_EVEN + Cell2<br/>Byte1 = Cell mask, Byte2 = 0x30"]
        S3_2["Step 3: +H_ODD<br/>Byte1 = Cell mask, Byte2 = 0x38"]
        S4_2["Step 4: +EN<br/>Byte2 = 0x78"]
    end

    S1_1 --> S2_1 --> S3_1 --> S4_1
    S1_2 --> S2_2 --> S3_2 --> S4_2
```

---

## 5. Decision Flow - Luồng quyết định

### 5.1 Balancing Decision

```mermaid
flowchart TD
    START_DEC([Start Decision]) --> GET_DATA[Get Cell<br/>Measurements]

    GET_DATA --> FIND_MIN[Find Vmin]
    GET_DATA --> FIND_MAX[Find Vmax]

    FIND_MIN --> CALC_DELTA[ΔV = Vmax - Vmin]
    FIND_MAX --> CALC_DELTA

    CALC_DELTA --> CHECK_THRESH{ΔV ><br/>Threshold?}

    CHECK_THRESH -->|No| NO_BAL[No Balance<br/>Needed]

    CHECK_THRESH -->|Yes| CHECK_TEMP{Temp<br/>OK?}

    CHECK_TEMP -->|No| NO_BAL_T[Temperature<br/>Fault]

    CHECK_TEMP -->|Yes| CHECK_OV{Over<br/>Voltage?}

    CHECK_OV -->|Yes| NO_BAL_OV[Over Voltage<br/>Fault]

    CHECK_OV -->|No| CHECK_UV{Under<br/>Voltage?}

    CHECK_UV -->|Yes| NO_BAL_UV[Under Voltage<br/>Fault]

    CHECK_UV -->|No| SELECT_TARGET[Select Target<br/>Cell = Vmin<br/>Cell thấp nhất]

    SELECT_TARGET --> SET_BAL[Set Balance<br/>Target = Vmin<br/>Pack → Vmin]

    SET_BAL --> RETURN_BAL[Return:<br/>Should Balance = True]

    NO_BAL --> RETURN_IDLE[Return:<br/>Should Balance = False]

    NO_BAL_T --> RETURN_FAULT[Return:<br/>Fault = Temp]
    NO_BAL_OV --> RETURN_FAULT
    NO_BAL_UV --> RETURN_FAULT
```

---

## 6. Control Flow - Luồng điều khiển

### 6.1 Giải thích "Monitor"

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                         MONITOR = THEO DÕI LIÊN TỤC                            │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  Monitor là vòng lặp chạy liên tục trong suốt quá trình cân bằng:           │
│                                                                              │
│  Mỗi lần lặp (10ms):                                                     │
│  1. Đọc Vmin (cell yếu đang được sạc)                                     │
│  2. Kiểm tra Vmin đã đạt target chưa                                      │
│  3. Kiểm tra Safety (nhiệt độ, dòng)                                      │
│  4. Điều chỉnh PWM nếu cần                                                │
│  5. Nếu Vmin đạt → Kết thúc cân bằng                                     │
│  6. Nếu Safety lỗi → Emergency Stop                                       │
│                                                                              │
│  Vòng lặp: Read → Check → Adjust → Continue / Stop                        │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 6.2 Enable Balancing - Chi tiết đầy đủ

```mermaid
flowchart TD
    START([Start Balance]) --> STEP1[Step 1:<br/>Select Cell Vmin]

    STEP1 --> A1[HC595_SelectCellMeas<br/>Cell yếu nhất]
    A1 --> D1[Delay 40ms<br/>Chờ sequence hoàn tất<br/>(4 steps × 10ms)]

    D1 --> STEP2[Step 2:<br/>Start DCDC]
    D1 --> PWM_EN[Start DCDC PWM<br/>DCDC_Start]

    PWM_EN --> D2[Delay 100ms<br/>Chờ DCDC ổn định]

    D2 --> STEP3[Step 3:<br/>Verify]

    STEP3 --> V_OUT[Read V_out<br/>DCDC_ReadVoltage]
    V_OUT --> OK_V{V_out OK?}

    OK_V -->|No| FAULT1[DCDC Fault<br/>Emergency Stop]
    OK_V -->|Yes| V_I[Read I_out<br/>DCDC_ReadCurrent]
    V_I --> OK_I{I_out OK?}

    OK_I -->|No| ADJ[Adjust PWM<br/>Giảm dòng]
    ADJ --> V_I

    OK_I -->|Yes| STEP4[Step 4:<br/>MONITOR]

    STEP4 --> M1[Read Vmin<br/>Cell yếu đang sạc]
    M1 --> CHK_V{Vmin đạt<br/>target?}

    CHK_V -->|Yes| DONE[Balance Done<br/>Stop DCDC]

    CHK_V -->|No| M2[Read Nhiệt độ<br/>Safety Check]
    M2 --> OK_T{Temp OK?}

    OK_T -->|No| FAULT2[Emergency Stop]
    OK_T -->|Yes| M3[Read I_out<br/>Current Check]
    M3 --> OK_C{I OK?}

    OK_C -->|No| ADJ2[Adjust PWM<br/>Giảm dòng]
    OK_C -->|Yes| NEXT[Next Tick<br/>10ms]

    NEXT --> M1

    FAULT1 --> END_E([Error])
    FAULT2 --> END_E
    DONE --> END_OK([Balance Complete])
```

### 6.3 Monitor Loop - Chi tiết

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                      MONITOR LOOP (Every 10ms)                              │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│    ┌──────────────────────────────────────────────────────────┐              │
│    │                    INSIDE MONITOR LOOP                      │              │
│    ├──────────────────────────────────────────────────────────┤              │
│    │                                                           │              │
│    │   1. Read Vmin (ADC)     ← Cell yếu đang được sạc      │              │
│    │          ↓                                                   │              │
│    │   2. Check Vmin OK?       ← Vmin ≥ target?              │              │
│    │          ↓                                                   │              │
│    │   3. Read Safety         ← Nhiệt, dòng                  │              │
│    │          ↓                                                   │              │
│    │   4. Adjust if needed    ← PWM duty                     │              │
│    │          ↓                                                   │              │
│    │   5. Continue / Stop    ← Next tick hoặc done          │              │
│    │                                                           │              │
│    └──────────────────────────────────────────────────────────┘              │
│                                                                              │
│    Loop exits when:                                                         │
│    - Vmin đạt target → Balance Complete                                    │
│    - Safety fault → Emergency Stop                                          │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 6.4 Disable Balancing

```mermaid
flowchart TD
    START_DIS([Start Disable]) --> STOP_PWM[Stop DCDC PWM<br/>DCDC_Stop]

    STOP_PWM --> DISABLE_EN[Disable EN<br/>ENA = 0]

    DISABLE_EN --> RESET_HC595[Reset HC595<br/>IDLE 0x00, 0x00]

    RESET_HC595 --> DISABLE_MUX[Disable MUX<br/>INH = 1]

    DISABLE_MUX --> CLEAR_FLAG[Clear Balance Flag]

    CLEAR_FLAG --> END_DIS([Done])
```

---

## 7. Safety Flow - Luồng an toàn

### 7.1 Safety Check

```mermaid
flowchart TD
    START_SAF([Start Safety<br/>Check]) --> CHECK_VOLTAGE{Voltage<br/>OK?}

    CHECK_VOLTAGE -->|V < 2.5V| FAULT_UV[Under Voltage<br/>Fault]

    CHECK_VOLTAGE -->|V > 4.3V| FAULT_OV[Over Voltage<br/>Fault]

    CHECK_VOLTAGE -->|OK| CHECK_TEMP{Temperature<br/>OK?}

    CHECK_TEMP -->|T > 60°C| FAULT_OT[Over Temp<br/>Fault]

    CHECK_TEMP -->|T < -20°C| FAULT_UT[Under Temp<br/>Fault]

    CHECK_TEMP -->|OK| CHECK_CURRENT{Current<br/>OK?}

    CHECK_CURRENT -->|I > 3A| FAULT_OC[Over Current<br/>Fault]

    CHECK_CURRENT -->|OK| CHECK_DCDC{DCDC<br/>OK?}

    CHECK_DCDC -->|V out<br/>Error| FAULT_DC[DCDC<br/>Fault]

    CHECK_DCDC -->|OK| ALL_OK[All Safety<br/>OK]

    FAULT_UV --> EMERGENCY[Emergency<br/>Stop]
    FAULT_OV --> EMERGENCY
    FAULT_OT --> EMERGENCY
    FAULT_UT --> EMERGENCY
    FAULT_OC --> EMERGENCY
    FAULT_DC --> EMERGENCY

    EMERGENCY --> DISABLE_ALL[Disable All<br/>Outputs]

    EMERGENCY --> LOG_FAULT[Log Fault<br/>Code]

    LOG_FAULT --> ALERT_HMI[Alert HMI<br/>Report Fault]

    ALL_OK --> RETURN_OK[Return:<br/>Safe]
```

---

## 8. Complete System Flow

### 8.1 Giải thích Full Flow

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                         FULL FLOW OVERVIEW                                     │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  MAIN LOOP (10ms tick):                                                     │
│                                                                              │
│  ┌─────────────────────────────────────────────────────────────────┐        │
│  │ MEASUREMENT: Đo 8 cells (400ms)                              │        │
│  │   - HC595 4-step sequence mỗi cell (40ms)                     │        │
│  │   - V_CELL settle 10ms                                         │        │
│  │   - ADC đọc V_CELL, NTC                                        │        │
│  │   - Tính Vmin, Vmax, ΔV                                       │        │
│  └─────────────────────────────────────────────────────────────────┘        │
│                              ↓                                                │
│  ┌─────────────────────────────────────────────────────────────────┐        │
│  │ DECISION: Quyết định cân bằng                                │        │
│  │   - Safety check                                               │        │
│  │   - Nếu ΔV > threshold → Enable balancing                      │        │
│  │   - Chọn cell = Vmin (cell yếu nhất)                         │        │
│  └─────────────────────────────────────────────────────────────────┘        │
│                              ↓                                                │
│  ┌─────────────────────────────────────────────────────────────────┐        │
│  │ CONTROL: Enable & Monitor                                       │        │
│  │   - Select Cell Vmin + Start DCDC                              │        │
│  │   - MONITOR: Vòng lặp theo dõi (10ms)                      │        │
│  │     • Read Vmin                                                │        │
│  │     • Check Vmin đạt target?                                   │        │
│  │     • Check Safety                                             │        │
│  │     • Adjust PWM if needed                                      │        │
│  │   - Done → Disable DCDC                                       │        │
│  └─────────────────────────────────────────────────────────────────┘        │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 8.2 Full Flow Diagram

```mermaid
flowchart TB
    subgraph "INITIALIZATION"
        START([Start]) --> GPIO[Init GPIO]
        GPIO --> SPI[Init SPI1]
        SPI --> ADC[Init ADC]
        ADC --> PWM[Init PWM]
        PWM --> INIT_DONE[Init Complete]
    end

    INIT_DONE --> TICK{10ms<br/>Tick?}

    TICK -->|No| TICK
    TICK -->|Yes| MEAS_START[Start Measure]

    subgraph "MEASUREMENT (400ms)"
        MEAS_START --> LOOP_CELL[Loop Cell 0-7]

        LOOP_CELL --> SEQ1[HC595 Step1<br/>L_EVEN/L_ODD]
        SEQ1 --> D1[Delay 10ms]
        D1 --> SEQ2[HC595 Step2<br/>H_EVEN]
        SEQ2 --> D2[Delay 10ms]
        D2 --> SEQ3[HC595 Step3<br/>H_ODD]
        SEQ3 --> D3[Delay 10ms]
        D3 --> SEQ4[HC595 Step4<br/>Routing complete]
        SEQ4 --> D4[Delay 10ms<br/>V_CELL settle]
        D4 --> READ[Read V, NTC<br/>Save Data]

        READ --> NEXT{Next<br/>Cell?}

        NEXT -->|Yes| LOOP_CELL
        NEXT -->|No| CALC[Calculate<br/>Vmin, Vmax, ΔV]
    end

    subgraph "DECISION"
        CALC --> SAF[Check Safety]

        SAF -->|Fail| FAULT[FAULT Handler<br/>Emergency Stop]
        FAULT --> LOG[Log Error]
        LOG --> UPDATE[Update HMI]

        SAF -->|Pass| CHK_DEL{ΔV ><br/>Threshold?}

        CHK_DEL -->|No| IDLE[IDLE<br/>No Balance]
        IDLE --> UPDATE

        CHK_DEL -->|Yes| SELECT[Select Cell = Vmin<br/>Cell yếu nhất]
    end

    subgraph "CONTROL"
        SELECT --> HC595_EN[HC595 Select Cell<br/>Vmin]

        HC595_EN --> DLY[Delay 50ms<br/>Sequence Done<br/>(4×10ms + 10ms)]

        DLY --> PWM_EN[Start DCDC PWM]

        PWM_EN --> DLY2[Delay 100ms<br/>DCDC Stable]

        DLY2 --> V_OUT[Read V_out<br/>Verify]

        V_OUT --> OK_V{V_out OK?}

        OK_V -->|No| FAULT_PWM[DCDC Fault<br/>Emergency]

        OK_V -->|Yes| MON_LABEL["MONITOR LOOP<br/>(Every 10ms)"]

        MON_LABEL --> READ_VMIN[Read Vmin<br/>Cell yếu]

        READ_VMIN --> CHK_V{Vmin đạt<br/>target?}

        CHK_V -->|Yes| STOP[Stop DCDC<br/>Done]

        CHK_V -->|No| READ_I[Read I_out<br/>Safety]

        READ_I --> CHK_I{I OK?}

        CHK_I -->|No| ADJ[Adjust PWM<br/>Reduce]

        CHK_I -->|Yes| READ_T[Read Temp<br/>Safety]

        ADJ --> READ_T
        READ_T --> CHK_T{Temp OK?}

        CHK_T -->|No| EMERG[Emergency<br/>Stop]

        CHK_T -->|Yes| NEXT_T[Next Tick<br/>10ms]

        NEXT_T --> READ_VMIN

        EMERG --> END_ERR([Error])
    end

    STOP --> DISABLE[Disable DCDC<br/>Reset HC595]
    DISABLE --> UPDATE_HMI[Update HMI]
    UPDATE_HMI --> TICK

    UPDATE --> TICK
```

### 8.3 Monitor Loop - Chi tiết trong Full Flow

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                      MONITOR LOOP (trong Full Flow)                           │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  Sau khi DCDC Started và Stable:                                             │
│                                                                              │
│  ┌──────────────────────────────────────────────────────────────────┐       │
│  │                  MONITOR LOOP (Every 10ms)                       │       │
│  ├──────────────────────────────────────────────────────────────────┤       │
│  │                                                                  │       │
│  │   1. Read Vmin        ← Cell yếu đang được sạc                 │       │
│  │          ↓                                                             │       │
│  │   2. Check Vmin?       ← Vmin ≥ target?                         │       │
│  │          ↓                                                             │       │
│  │   3. Read I_out        ← Safety: dòng có OK?                      │       │
│  │          ↓                                                             │       │
│  │   4. Adjust if needed   ← PWM duty                               │       │
│  │          ↓                                                             │       │
│  │   5. Read Temp         ← Safety: nhiệt độ OK?                    │       │
│  │          ↓                                                             │       │
│  │   6. Next Tick or Exit ← Continue / Done / Fault                  │       │
│  │                                                                  │       │
│  └──────────────────────────────────────────────────────────────────┘       │
│                                                                              │
│  Exit conditions:                                                           │
│  - Vmin đạt target → Balance Complete                                       │
│  - Safety fault → Emergency Stop                                             │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```
        UPDATE_HMI2 --> MAIN_LOOP
    end
```

---

## 9. Timing Diagram

### 9.1 Measurement Timing

```
┌─────────────────────────────────────────────────────────────────────────────┐
│               MEASUREMENT TIMING (400ms per full scan)                     │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  Per Excel BLC_sequence sheet: 4 steps, each step = 10ms                   │
│  Per Excel Cell_V & Cell_VR sheet: V_CELL & V_RC sample rate = 10ms       │
│                                                                              │
│  Cell 0:    │Step1│ │Step2│ │Step3│ │Step4│ │Settle│ │Read│            │
│             │ 10ms │ │ 10ms│ │ 10ms│ │ 10ms│ │ 10ms│ │ADC │             │
│                                              ↑ V_CELL readable here        │
│  Cell 1:    │Step1│ │Step2│ │Step3│ │Step4│ │Settle│ │Read│            │
│             │ 10ms │ │ 10ms│ │ 10ms│ │ 10ms│ │ 10ms│ │ADC │             │
│  ...                                                                        │
│  Cell 7:    │Step1│ │Step2│ │Step3│ │Step4│ │Settle│ │Read│            │
│                                                                              │
│  ───────────────────────────────────────────────────────────────────────     │
│  Total: 8 × 50ms = 400ms                                                  │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 9.2 HC595 Sequence Timing

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                    HC595 SEQUENCE TIMING                                  │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  IDLE:       │───────────────│                                          │
│              │ Byte1=0x00     │                                          │
│              │ Byte2=0x00     │                                          │
│                                                                              │
│  Step1:       │─────│10ms│───│                                          │
│              │ L_ODD=1        │  (ODD cell)                              │
│              │ Byte2=0x20     │                                          │
│                                                                              │
│  Step2:       │─────│10ms│───│                                          │
│              │ L+H_EVEN+Cell │                                          │
│              │ Byte1=CELL     │                                          │
│              │ Byte2=0x30     │                                          │
│                                                                              │
│  Step3:       │─────│10ms│───│                                          │
│              │ +H_ODD         │ ◄── V_CELL READ HERE                     │
│              │ Byte2=0x38     │                                          │
│                                                                              │
│  Step4:       │────────────────│                                          │
│              │ +EN            │ ◄── DCDC ENABLE                           │
│              │ Byte2=0x78     │                                          │
│                                                                              │
│  END:        │────────────────│                                          │
│              │ EN=1           │                                          │
│              │ DCDC ON        │                                          │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

---

## 10. State Machine

### 10.1 System State Machine

```mermaid
stateDiagram-v2
    [*] --> INIT : Power On

    INIT --> STANDBY : Init Complete
    STANDBY --> MEASURING : Start Measure
    MEASURING --> STANDBY : Measure Done

    STANDBY --> DECIDING : Calculate
    DECIDING --> STANDBY : No Balance

    DECIDING --> BALANCING : Balance Needed
    BALANCING --> STANDBY : Balance Done

    STANDBY --> FAULT : Safety Error
    FAULT --> STANDBY : Fault Clear

    BALANCING --> FAULT : Error Detected

    INIT --> FAULT : Init Error
    STANDBY --> [*] : Power Off
    BALANCING --> [*] : Power Off
    FAULT --> [*] : Power Off
```

### 10.2 HC595 State Machine

```mermaid
stateDiagram-v2
    [*] --> IDLE : Reset

    IDLE --> STEP1 : Select Cell
    STEP1 --> STEP2 : Wait 10ms
    STEP2 --> STEP3 : Wait 10ms
    STEP3 --> STEP4 : Wait 10ms (V readable)

    STEP4 --> BALANCING : Enable Balance
    BALANCING --> IDLE : Disable Balance

    STEP4 --> IDLE : Deselect
    BALANCING --> IDLE : Emergency Stop

    STEP1 --> IDLE : Cancel
    STEP2 --> IDLE : Cancel
    STEP3 --> IDLE : Cancel
```

---

## 11. Data Structures

### 11.1 Cell Data

```mermaid
classDiagram
    class CellData {
        +uint16_t voltage_mv
        +int16_t temperature_dC
        +uint16_t resistance_mR
        +bool valid
    }

    class CellsSnapshot {
        +CellData cells[8]
        +uint32_t timestamp_ms
        +uint16_t v_min_mv
        +uint16_t v_max_mv
        +uint16_t delta_v_mv
    }

    class BalancingDecision {
        +bool should_balance
        +uint8_t target_cell
        +uint16_t delta_v_mv
        +uint16_t v_min_mv
    }

    CellsSnapshot "8" --> "1" CellData : contains
    BalancingDecision --> CellsSnapshot : based on
```

---

## 12. Quick Reference

### 12.1 HC595 Sequence Quick Ref

| State | Byte 1 | Byte 2 | Action |
|--------|---------|---------|--------|
| IDLE | 0x00 | 0x00 | All OFF |
| Step1 (ODD) | 0x00 | 0x20 | L_ODD |
| Step1 (EVEN) | 0x00 | 0x10 | L_EVEN |
| Step2 | Cell mask | 0x30 | +H_EVEN |
| Step3 | Cell mask | 0x38 | +H_ODD |
| Step4 | Cell mask | 0x78 | +EN |

### 12.2 Timing Summary

| Operation | Time |
|-----------|------|
| Step delay | 10ms |
| Measure 1 cell | 50ms |
| Measure 8 cells | 400ms |
| Full balancing cycle | ~1s |

---

## 13. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial document |
| 1.1 | 2026-07-01 | SA | Fix: Target = Vmin (cell thấp nhất), not Vmax |
| 1.2 | 2026-07-01 | SA | Add: DCDC stable wait step, verify V_out before monitor |
| 1.3 | 2026-07-01 | SA | Clarify: Monitor = Theo dõi liên tục trong vòng lặp 10ms |
| 1.4 | 2026-07-01 | SA | Update Full Flow Diagram với Monitor chi tiết |

---

*Document type: Algorithm Flowchart*
*Owner: Solution Architect*
