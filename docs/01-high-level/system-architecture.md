# System Architecture

## 1. Tổng quan Kiến trúc

### 1.1 Architecture Overview

Hệ thống BMS được thiết kế theo kiến trúc **Distributed Control** với 2 MCU chính:

```mermaid
graph TB
    subgraph "User Interface Layer"
        HMI[DWIN DGUS II T5L<br/>480x272 Display]
    end

    subgraph "Gateway Layer"
        ESP32[ESP32-C3<br/>WiFi/BLE Gateway]
    end

    subgraph "Control Layer"
        STM32[STM32F103CBT6<br/>Main Controller]
    end

    subgraph "Power Layer"
        DCDC[DCDC Converter<br/>12V → 5V, 3.3V]
        BOOST[Boost Charge Pump<br/>PWM Control]
        RELAY[Relay Control]
    end

    subgraph "Cell Layer"
        CELLS[8x Lithium Cells<br/>~120V Pack]
        BAL[Balancing Circuits<br/>74HC595 + MOSFETs]
        NTC[NTC Temperature<br/>8 Channels]
    end

    subgraph "Power Supply"
        HV[HV Power<br/>120V]
        LV[LV Power<br/>12V Input]
    end

    %% Connections
    HMI <-->|RS485<br/>115200 N81| STM32
    ESP32 <-->|UART1<br/>115200| STM32
    ESP32 <-->|WiFi/MQTT| CLOUD[Cloud Server<br/>OTA Updates]
    STM32 -->|SPI| BAL
    STM32 -->|PWM| DCDC
    STM32 -->|PWM| BOOST
    STM32 -->|IO| RELAY
    STM32 -->|ADC| CELLS
    STM32 -->|ADC| NTC
    HV --> DCDC
    HV --> BOOST
    LV --> STM32
```

### 1.2 Component Responsibilities

| Component | Responsibility | Key Interface |
|-----------|---------------|---------------|
| **STM32F103CBT6** | Main control: ADC, Balancing, PWM, Safety | SPI, UART, PWM, ADC |
| **ESP32-C3** | Gateway: WiFi, MQTT, OTA, Debug | UART1 to STM32, WiFi to Cloud |
| **DWIN T5L** | HMI: Display, User input | RS485 to STM32 |
| **74HC595** | IO Expansion: Balance MOSFET control | SPI from STM32 |
| **DCDC/BOOST** | Power conversion: Voltage regulation | PWM from STM32 |

---

## 2. Architecture Decisions

### 2.1 Tại sao phân tách STM32 và ESP32?

**Decision:** Sử dụng 2 MCU thay vì 1 MCU duy nhất.

| Consideration | STM32F103 | ESP32-C3 |
|---------------|-----------|----------|
| **Real-time control** | ✅ Excellent (Baremetal/HAL) | ⚠️ RTOS needed |
| **WiFi/BLE** | ❌ No native WiFi | ✅ Integrated |
| **ADC precision** | ✅ 12-bit, fast sampling | ⚠️ Limited |
| **Power consumption** | ✅ Low | ⚠️ Higher |
| **Security (OTA)** | ✅ Isolated bootloader | ✅ Secure boot available |

**Rationale:**
- STM32 đảm bảo real-time control cho ADC và PWM - critical cho safety
- ESP32 xử lý WiFi connectivity và OTA - không ảnh hưởng timing của control loop
- Isolation: Lỗi WiFi/OTA không ảnh hưởng main control

### 2.2 Tại sao dùng 74HC595 thay vì direct GPIO?

**Decision:** Dùng 74HC595 shift register để điều khiển 16 balancing MOSFETs.

**Rationale:**
- STM32F103CBT6 có ~48 GPIO, nhưng nhiều chân đã dùng cho ADC, UART, PWM
- 74HC595 chỉ cần 3 GPIO (SPI) để điều khiển 16 outputs
- Cho phép mở rộng dễ dàng nếu cần thêm channels
- 2x 74HC595 cascade = 16 outputs cho 8 cells + control signals

### 2.3 Tại sao RS485 cho HMI?

**Decision:** Dùng RS485 thay vì UART TTL trực tiếp.

**Rationale:**
- RS485 có khả năng chống nhiễu tốt hơn trong môi trường công nghiệp
- Hỗ trợ khoảng cách truyền xa hơn (dài hơn cables)
- DWIN DGUS II T5L hỗ trợ native RS485
- Cần RS232 transceiver vì STM32 UART output ở TTL level

---

## 3. Data Flow Architecture

### 3.1 Main Control Loop

```mermaid
sequenceDiagram
    participant ADC as ADC Channels
    participant STM32 as STM32F103
    participant BAL as 74HC595<br/>Balancing
    participant DCDC as DCDC PWM
    participant HMI as DWIN HMI
    participant ESP as ESP32 Gateway

    loop Every 10ms (V_CELL), 100ms (NTC)
        ADC->>STM32: Read voltages
        ADC->>STM32: Read temperatures
        ADC->>STM32: Read currents
    end

    STM32->>STM32: Calculate SOC, balance needs

    alt Balance needed
        STM32->>STM32: Determine target cells
        STM32->>STM32: Calculate duty cycle
        STM32->>BAL: Shift register data
        STM32->>DCDC: Adjust PWM duty
    end

    STM32->>HMI: Update display data
    STM32->>ESP: Send telemetry
    ESP->>CLOUD: Publish MQTT

    alt OTA trigger
        CLOUD->>ESP: OTA command
        ESP->>STM32: Initiate update
        STM32->>ESP: YMODEM transfer
    end
```

### 3.2 Balancing Data Flow

```mermaid
graph LR
    subgraph "Input"
        V[Cell Voltages<br/>8x ADC]
        T[Temperatures<br/>8x NTC]
    end

    subgraph "Processing"
        BM[Balance Manager]
        SM[Sequence Manager]
        DM[Duty Manager]
    end

    subgraph "Output"
        HC1[74HC595-1<br/>Cell 0-7]
        HC2[74HC595-2<br/>Control]
        PWM[DCDC PWM<br/>Phase-shifted]
    end

    V --> BM
    T --> BM
    BM --> SM
    SM --> HC1
    BM --> DM
    DM --> PWM
    HC1 --> MOSFET[MOSFET Drivers]
    PWM --> MOSFET
```

---

## 4. Memory Architecture

### 4.1 STM32 Flash Layout

```mermaid
graph TB
    subgraph "STM32F103CBT6 Flash (128KB)"
        BL[Bootloader<br/>16KB<br/>0x08000000]
        APP[Application<br/>~100KB<br/>0x08004000]
        CFG[Config Storage<br/>~8KB<br/>0x0801E000]
    end

    subgraph "External SPI Flash (64Mb)"
        FW[ESP32 Firmware<br/>~2MB]
        ASSETS[HMI Assets<br/>DGUS files]
    end
```

### 4.2 VP Memory Map (DWIN Display)

| VP Range | Description | Data Format |
|----------|-------------|-------------|
| `0x1000-0x100F` | Overview: diff V, balance I, max V/T | 16-bit integers |
| `0x1101-0x1108` | Cell Voltages (8 cells) | Scale x100 (1265 = 12.65V) |
| `0x1201-0x1208` | Cell Temperatures (8 cells) | Scale x10 (330 = 33.0°C) |
| `0x1301-0x1308` | Cell Resistances (8 cells) | Scale x10 (114 = 11.4mΩ) |
| `0x2000-0x2020` | Settings | User configurable |

---

## 5. Security Architecture

```mermaid
graph TB
    subgraph "STM32 Secure Boot"
        BL1[Bootloader Auth]
        CHECK[CRC/SHA256 Check]
        RECOVER[Recovery Mode]
    end

    subgraph "ESP32 Secure OTA"
        HTTPS[HTTPS Download]
        VERIFY[SHA256 Verify]
        ROLLBACK[Version Rollback]
    end

    subgraph "Safety Monitor"
        WDT[Watchdog Timer]
        FSAFE[Fail-Safe Outputs]
        TEMP[Temperature Limits]
    end
```

### 5.1 Safety Mechanisms

| Mechanism | Implementation | Behavior on Failure |
|-----------|---------------|---------------------|
| Watchdog | IWDG (STM32) | System reset |
| CRC Check | CRC peripheral (STM32) | Bootloader stays |
| Over-temperature | NTC monitoring | Disable balancing |
| Over-voltage | ADC monitoring | Open relay |
| Fail-safe outputs | Hardware bias | MOSFETs OFF by default |

---

## 6. Traceability Matrix

| Requirement | Implementation | Document |
|-------------|----------------|----------|
| 8-cell monitoring | 8x ADC channels | [HW: MCU Pinout](03-hardware/mcu-pinout.md) |
| Cell balancing | 74HC595 + MOSFETs | [Balancing Hardware](02-balancing/balancing-hardware.md) |
| Phase-shifted PWM | TIM1, TIM4 PWM | [PWM Config](03-hardware/pwm-configuration.md) |
| HMI display | DWIN RS485 | [HMI Interface](05-interfaces/hmi-interface.md) |
| OTA update | YMODEM + Cloud | [OTA Flow](05-interfaces/cloud-ota.md) |
| Safety monitoring | IWDG + ADC limits | [Safety Rules](06-safety/safety-rules.md) |

---

## 7. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial architecture document |

---

*Document type: Solution Architecture*
*Owner: Solution Architect*
