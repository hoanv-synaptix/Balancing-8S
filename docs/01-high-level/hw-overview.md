# Hardware Overview - Tổng quan Phần cứng

## 1. System Block Diagram

```mermaid
graph TB
    subgraph "Power Input"
        HV[HV Supply<br/>120V DC]
        LV[LV Supply<br/>12V DC]
    end

    subgraph "Power Distribution"
        subgraph "HV Power"
            HV_NET[+120V_HV<br/>GND_HV]
        end
        subgraph "LV Power"
            PWR_TREE[Power Tree]
            DCDC[DCDC 12V→5V<br/>3.3V]
            BOOST[Boost Converter<br/>+20V]
        end
    end

    subgraph "Main Controller - STM32F103CBT6"
        subgraph "Peripherals"
            ADC[ADC Unit]
            PWM[PWM Timers]
            SPI[SPI Interface]
            UART[UART Ports]
        end
        subgraph "Control"
            CTRL[Main Control]
            SAFETY[Safety Monitor]
        end
    end

    subgraph "External Components"
        ESP32[ESP32-C3<br/>Gateway]
        DWIN[DWIN T5L<br/>HMI Display]
        EXT_FLASH[64Mb SPI<br/>Flash]
    end

    subgraph "Cell Interface"
        CELLS[8x Li-ion<br/>Battery Pack]
        BAL[Balancing<br/>Circuits]
        NTC[8x NTC<br/>Temp Sensors]
    end

    subgraph "Power Control"
        RELAY[Relay]
        DCDC_CTRL[DCDC<br/>Controller]
    end

    %% Power connections
    HV --> HV_NET
    HV_NET --> DCDC_CTRL
    HV_NET --> BAL
    LV --> PWR_TREE
    PWR_TREE --> DCDC
    DCDC -->|+3.3V, +5V| STM32[STM32F103CBT6]
    PWR_TREE --> BOOST

    %% Control connections
    STM32 -->|PWM| DCDC_CTRL
    STM32 -->|PWM| BOOST
    STM32 -->|IO| RELAY
    STM32 -->|SPI| BAL
    STM32 -->|UART2| DWIN
    STM32 -->|UART1| ESP32
    STM32 -->|SPI| EXT_FLASH

    %% Sensing connections
    CELLS -->|ADC| STM32
    CELLS --> BAL
    NTC -->|ADC| STM32
```

---

## 2. Main Components

### 2.1 MCU - STM32F103CBT6

| Specification | Value |
|--------------|-------|
| Core | ARM Cortex-M3 |
| Flash | 128 KB |
| RAM | 20 KB |
| Clock | 72 MHz (8 MHz crystal) |
| Package | LQFP-48 |
| ADC | 12-bit, 10 channels |
| Timers | 4x 16-bit (TIM1 advanced, TIM2-TIM4 general) |
| SPI | 2x (SPI1, SPI2) |
| UART | 3x (UART1, UART2, UART3) |

**Rationale:** STM32F103 được chọn vì:
- Đủ GPIO cho 8-cell BMS với ADC, PWM, UART
- Hỗ trợ hardware CRC cho safety
- Có IWDG cho watchdog
- Giá thành hợp lý, availability tốt

### 2.2 Gateway - ESP32-C3

| Specification | Value |
|--------------|-------|
| Core | RISC-V single-core |
| WiFi | 802.11 b/g/n |
| Bluetooth | BLE 5.0 |
| Flash | 4 MB (embedded) |
| Working Voltage | 3.3V |

**Rationale:** ESP32-C3 được chọn vì:
- Native WiFi + BLE integration
- ESP-IDF hỗ trợ OTA tốt
- Secure boot và flash encryption
- Giá thành thấp, documentation phong phú

### 2.3 Display - DWIN T5L

| Specification | Value |
|--------------|-------|
| Resolution | 480x272 |
| Interface | UART RS485 |
| Baudrate | 115200 N81 |
| Touch | Optional |

---

## 3. Power Architecture

### 3.1 Power Tree

```mermaid
graph LR
    subgraph "Input Power"
        HVIN[+120V DC<br/>HV Supply]
        LVIN[+12V DC<br/>LV Supply]
    end

    subgraph "Power Conversion"
        DCDC_12[DCDC 12V→5V/3.3V]
        DCDC_AUX[Aux DC-DC<br/>±5V, ±12V]
        BOOST[Boost<br/>+20V]
    end

    subgraph "Power Domains"
        P3V3[+3.3V Digital]
        P5V[+5V Digital]
        P5VA[+5V Analog]
        P3V3A[+3.3V Analog]
        P12V[+12V]
        P20V[+20V]
        N5V[-5V Analog]
    end

    subgraph "Loads"
        MCU[STM32F103]
        ESP[ESP32-C3]
        DWIN[DWIN Display]
        BAL[Balancing<br/>Circuits]
        NTC[NTC<br/>Sensors]
    end

    %% Connections
    HVIN -->|HV| DCDC_AUX
    DCDC_AUX --> P12V
    DCDC_AUX --> P20V
    DCDC_AUX --> P5VA
    DCDC_AUX --> N5V

    LVIN --> P12V

    P12V --> DCDC_12
    DCDC_12 --> P3V3
    DCDC_12 --> P5V

    P3V3 --> MCU
    P3V3 --> ESP
    P5V --> DWIN
    P12V --> DWIN
    P20V --> BAL
    P5VA --> NTC
    P3V3A --> NTC
```

### 3.2 Power Budget (Estimate)

| Rail | Voltage | Current | Purpose |
|------|---------|---------|---------|
| +3.3V_D | 3.3V | 150mA | MCU, ESP32, Flash |
| +5V_D | 5V | 100mA | DWIN, RS485 transceiver |
| +3.3V_A | 3.3V | 10mA | NTC reference |
| +5V_A | 5V | 10mA | NTC multiplexer |
| -4.9V_A | -5V | 5mA | NTC bias (negative) |
| +12V | 12V | 500mA | Relay, power stage |
| +20V | 20V | 2A max | Boost converter |

---

## 4. Signal Architecture

### 4.1 Signal Flow

```mermaid
graph LR
    subgraph "Cell Monitoring"
        VOLTS[Cell Voltages<br/>PB0, PB1]
        TEMPS[Temperatures<br/>PA4, PA5+MUX]
    end

    subgraph "Power Control"
        DCDC_PWM[DCDC PWM<br/>PA8, PA11]
        BOOST_PWM[Boost PWM<br/>PB7]
        RELAY[Relay<br/>PB8]
    end

    subgraph "IO Expansion"
        HC595[74HC595<br/>SPI1]
        SHIFT[Shift Register<br/>16 outputs]
    end

    subgraph "Communication"
        RS485[RS485 HMI<br/>PA1-PA3]
        UART1[UART ESP32<br/>PA9-PA10]
        DEBUG[Debug UART<br/>PB10-PB11]
    end

    subgraph "External Memory"
        FLASH[64Mb SPI<br/>PB12-PB15]
    end

    %% Signal connections
    VOLTS -->|ADC| MCU[STM32F103]
    TEMPS -->|ADC| MCU
    MCU --> DCDC_PWM
    MCU --> BOOST_PWM
    MCU --> RELAY
    MCU -->|SPI| HC595
    HC595 --> SHIFT
    MCU --> RS485
    MCU --> UART1
    MCU --> DEBUG
    MCU --> FLASH
```

---

## 5. Pin Assignment Summary

### 5.1 Full Pin Map

| Pin | Function | Description |
|-----|----------|-------------|
| PA0 | GPIO | HMI Power Enable |
| PA1 | UART2_RTS | RS485 Transmit Enable |
| PA2 | UART2_TX | RS485 TX |
| PA3 | UART2_RX | RS485 RX |
| PA4 | ADC1_IN4 | On-board NTC |
| PA5 | ADC1_IN5 | External NTC (via MUX) |
| PA6 | ADC1_IN6 | DCDC Voltage sense |
| PA7 | ADC2_IN7 | DCDC Current sense |
| PA8 | TIM1_CH1 | DCDC PWM A |
| PA9 | UART1_TX | ESP32 TX |
| PA10 | UART1_RX | ESP32 RX |
| PA11 | TIM1_CH4 | DCDC PWM B |
| PA12 | GPIO | ESP32 Wake |
| PA13 | SWDIO | Debug SWD |
| PA14 | SWCLK | Debug SWCLK |
| PA15 | SPI1_NSS | HC595 Latch |
| PB0 | ADC1_IN8 | Cell voltage |
| PB1 | ADC1_IN9 | RC voltage |
| PB2 | GPIO | MUX control |
| PB3 | SPI1_SCK | HC595 Clock |
| PB4 | GPIO | HC595 Output Enable |
| PB5 | SPI1_MOSI | HC595 Data |
| PB6 | GPIO | HC595 Master Reset |
| PB7 | TIM4_CH2 | Boost PWM |
| PB8 | GPIO | Relay control |
| PB9 | GPIO | MUX enable |
| PB10 | UART3_TX | Debug TX |
| PB11 | UART3_RX | Debug RX |
| PB12 | SPI2_NSS | External Flash CS |
| PB13 | SPI2_SCK | External Flash Clock |
| PB14 | SPI2_MISO | External Flash MISO |
| PB15 | SPI2_MOSI | External Flash MOSI |
| PC13-15 | GPIO | MUX selector (A/B/C) |

### 5.2 Pin Usage by Function

```mermaid
pie "ADC Inputs" {
    "Cell Sensing : 2" : 2
    "DCDC V/I : 2" : 2
    "NTC : 2" : 2
    "Available : 4" : 4
}
```

| Function | Pin Count | Percentage |
|----------|-----------|------------|
| ADC Inputs | 6 | 12.5% |
| PWM Outputs | 3 | 6.25% |
| GPIO | 10 | 20.8% |
| SPI | 6 (3 pins) | 6.25% |
| UART | 6 (3 ports) | 12.5% |
| Reserved/Debug | 4 | 8.3% |

---

## 6. Hardware Safety Design

### 6.1 Safety Architecture

```mermaid
graph TB
    subgraph "Hardware Safety Layers"
        BIAS[Hardware Bias<br/>Default OFF]
        GATE[Gate Driver<br/>Protection]
        WDT[Watchdog<br/>Timeout]
        OVP[Over-Voltage<br/>Protection]
        OTP[Temperature<br/>Protection]
    end

    subgraph "Software Safety Layers"
        INIT[Safe Init<br/>Sequence]
        MON[Continuous<br/>Monitoring]
        FSM[State Machine<br/>Validation]
    end

    subgraph "Fail-Safe Actions"
        OFF[All OFF]
        REL[Open Relay]
        ALERT[Alert HMI]
        RESET[System Reset]
    end

    BIAS --> GATE
    INIT --> MON
    MON --> FSM
    OVP --> OFF
    OTP --> OFF
    WDT --> RESET
    FSM --> OFF
    FSM --> ALERT
```

### 6.2 Safety Design Principles

| Principle | Implementation | Verification |
|-----------|---------------|--------------|
| **Default Safe State** | All MOSFETs OFF at power-up | Measure gate voltage |
| **Hardware Bias** | Gate pull-down resistors | Check during reset |
| **Watchdog** | IWDG with appropriate timeout | Trigger fault condition |
| **Over-temperature** | NTC monitoring + hardware cutoff | Thermal test |
| **Over-voltage** | ADC monitoring + relay control | Apply over-voltage |

---

## 7. Mechanical / Environmental

### 7.1 Operating Conditions

| Parameter | Min | Max | Unit |
|-----------|-----|-----|------|
| Supply Voltage | 10 | 15 | V |
| Operating Temp | -20 | 60 | °C |
| Storage Temp | -40 | 85 | °C |
| Humidity | 10 | 90 | %RH |

### 7.2 Connector Summary

| Connector | Type | Pins | Purpose |
|-----------|------|------|---------|
| CELL_BALANCING_CONN | Molex | TBD | Cell tap + balancing |
| CELL_VT_CONN | Molex | TBD | Voltage/temp sense |
| RS485_HMI_CONN | RJ45 | 4 | HMI connection |
| PWR_HV | Anderson | 2 | High voltage input |
| EX_12V | Barrel | 2 | External 12V input |

---

## 8. Related Documents

| Document | Description |
|----------|-------------|
| [MCU Pinout](../03-hardware/mcu-pinout.md) | Chi tiết phân bổ chân |
| [Power Tree](../03-hardware/power-tree.md) | Chi tiết power architecture |
| [ADC Configuration](../03-hardware/adc-configuration.md) | ADC setup và timing |
| [PWM Configuration](../03-hardware/pwm-configuration.md) | PWM parameters |
| [Balancing Hardware](../02-balancing/balancing-hardware.md) | Balancing circuit detail |

---

## 9. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial document |

---

*Document type: Solution Architecture - Hardware*
*Owner: Solution Architect*
