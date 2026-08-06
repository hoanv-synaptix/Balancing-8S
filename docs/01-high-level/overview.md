# PWM BMS - Tổng quan Dự án

## 1. Giới thiệu

**PWM BMS** là hệ thống **Battery Management System** dùng để quản lý và cân bằng pin lithium 8 cell với điều khiển **phase-shifted PWM**.

### 1.1 Mục tiêu dự án

| Mục tiêu | Mô tả |
|-----------|--------|
| **Quản lý pin** | Giám sát điện áp, nhiệt độ, dòng điện của 8 cell lithium |
| **Cân bằng pin** | Đảm bảo all cells có cùng mức charge - kéo dài tuổi thọ pack |
| **Hiển thị** | Giao diện người dùng trên màn hình DWIN |
| **Kết nối** | WiFi gateway cho remote monitoring và OTA |
| **An toàn** | Safety-first design với hardware và software safeguards |

### 1.2 Key Features

- **8-cell monitoring** với 12-bit ADC precision
- **Passive balancing** sử dụng 74HC595 shift register
- **Phase-shifted PWM** 100kHz cho reduced EMI
- **RS485 HMI** với DWIN DGUS II T5L display
- **WiFi/BLE gateway** qua ESP32-C3
- **OTA updates** qua cloud (ESP32) và serial YMODEM (STM32)
- **Safety monitoring** với watchdog và over-voltage/over-temperature protection

---

## 2. System Overview

```mermaid
graph TB
    subgraph "PWM BMS System"
        subgraph "User"
            USER[User]
            HMI[DWIN Display<br/>480x272]
        end

        subgraph "Gateway (ESP32-C3)"
            WIFI[WiFi]
            MQTT[MQTT]
            OTA_CLOUD[Cloud OTA]
        end

        subgraph "Controller (STM32F103CBT6)"
            MAIN[Main Control]
            ADC[ADC<br/>12-bit]
            BAL[Balancing<br/>74HC595]
            PWM[DCDC PWM]
        end

        subgraph "Power"
            DCDC[DCDC<br/>Converter]
            BOOST[Boost<br/>Converter]
            RELAY[Relay]
        end

        subgraph "Battery Pack"
            CELLS[8x Li-ion<br/>~120V]
            NTC[8x NTC<br/>Sensors]
        end
    end

    USER <--> HMI
    WIFI <--> MQTT
    MAIN <--> HMI
    MAIN <--> WIFI
    MAIN --> BAL
    MAIN --> PWM
    MAIN --> RELAY
    PWM --> DCDC
    BOOST -.->|Power| DCDC
    MAIN --> ADC
    ADC --> CELLS
    ADC --> NTC
    DCDC --> CELLS
    BAL --> CELLS
```

---

## 3. Hardware Specifications

### 3.1 Main Components

| Component | Part | Quantity | Notes |
|-----------|------|----------|-------|
| Main MCU | STM32F103CBT6 | 1 | ARM Cortex-M3, 72MHz |
| Gateway MCU | ESP32-C3 | 1 | WiFi/BLE, RISC-V |
| Display | DWIN T5L | 1 | 480x272, RS485 |
| Shift Register | 74HC595 | 2 | 16-bit output |
| External Flash | 64Mb SPI | 1 | Firmware storage |

### 3.2 Input/Output

| Type | Count | Description |
|------|-------|-------------|
| Cell voltage inputs | 8 | 12-bit ADC, ±10mV accuracy |
| Temperature inputs | 8 | NTC sensors |
| DCDC voltage sense | 1 | Voltage monitoring |
| DCDC current sense | 1 | Current monitoring |
| Balancing outputs | 16 | MOSFET gate control |
| PWM outputs | 3 | DCDC and Boost control |
| Relay control | 1 | Main pack connection |
| Communication | 3 | UART, RS485, SPI |

---

## 4. Firmware Architecture

### 4.1 Dual-MCU Design

| MCU | Role | OS | Update Frequency |
|-----|------|----|-----------------|
| **STM32F103** | Real-time control | Baremetal/HAL | 10ms control loop |
| **ESP32-C3** | Connectivity | FreeRTOS | 1s telemetry |

**Rationale:** Tách biệt real-time control (safety-critical) khỏi connectivity (non-critical) để đảm bảo determinism và safety.

### 4.2 STM32 Modules

| Module | Responsibility |
|--------|---------------|
| `adc_manager` | ADC acquisition, calibration |
| `balance_manager` | Balancing algorithm, 74HC595 control |
| `hmi_manager` | DWIN protocol communication |
| `safety_monitor` | Limit checking, fault handling |
| `pwm_manager` | DCDC, Boost PWM control |
| `config_manager` | Persistent configuration |

### 4.3 ESP32 Components

| Component | Responsibility |
|-----------|---------------|
| `gateway_wifi` | WiFi station mode |
| `gateway_mqtt` | MQTT client, telemetry |
| `gateway_web` | Local web UI (Mongoose) |
| `ota_cloud` | ESP32 firmware OTA |
| `stm32_ota` | STM32 serial OTA via YMODEM |

---

## 5. Safety Features

### 5.1 Safety Architecture

```mermaid
graph TB
    subgraph "Hardware Safety"
        BIAS[Hardware Bias<br/>Default OFF]
        WDT[Watchdog<br/>IWDG]
        OTP[Over-Temp<br/>Hardware Cutoff]
    end

    subgraph "Software Safety"
        INIT[Safety Init<br/>Sequence]
        MON[Continuous<br/>Monitoring]
        FSM[Safety<br/>State Machine]
    end

    subgraph "Fail-Safe Actions"
        OFF[All Outputs OFF]
        REL[Open Relay]
        ALERT[Alert + Log]
    end

    BIAS --> OFF
    WDT -->|Reset| INIT
    OTP --> OFF
    INIT --> MON
    MON --> FSM
    FSM --> OFF
    FSM --> ALERT
    FSM --> REL
```

### 5.2 Safety Rules

| Rule | Implementation |
|------|---------------|
| All MOSFETs OFF at boot | `boot_safety_force_outputs_off()` call |
| Hardware bias | Gate pull-down on all balance signals |
| Watchdog | IWDG with 1s timeout |
| Temperature limit | NTC monitoring + auto-disable |
| Voltage limits | Min/max checking before balancing |

---

## 6. Communication Protocols

### 6.1 STM32 ↔ ESP32

| Protocol | Interface | Speed |
|----------|-----------|-------|
| Serial | UART1 | 115200 N81 |

Frame format: `0x55 0xAA [CMD] [LEN] [DATA...] [CRC]`

### 6.2 STM32 ↔ DWIN

| Protocol | Interface | Speed |
|----------|-----------|-------|
| RS485 | UART2 | 115200 N81 |

Frame format: `5A A5 [LEN] 82 [VP_H] [VP_L] [DATA...]`

### 6.3 ESP32 ↔ Cloud

| Protocol | Interface | Security |
|----------|-----------|----------|
| MQTT | WiFi | TLS |
| HTTPS | WiFi | TLS |

---

## 7. OTA Strategy

### 7.1 ESP32 OTA Flow

```mermaid
sequenceDiagram
    participant ESP as ESP32-C3
    participant CLOUD as GitHub Releases

    loop Every hour
        ESP->>CLOUD: Check ota-manifest.json
        CLOUD-->>ESP: Manifest response
        alt New version
            ESP->>CLOUD: Download firmware.bin
            ESP->>ESP: SHA256 verify
            ESP->>ESP: Flash to ota_1
            ESP->>ESP: Set boot partition
            ESP->>ESP: Reboot
        end
    end
```

### 7.2 STM32 OTA Flow

```mermaid
sequenceDiagram
    participant ESP as ESP32-C3
    participant STM as STM32 Bootloader
    participant FLASH as STM32 Flash

    ESP->>STM: Send 0x55 sync
    STM-->>ESP: Send 'C' (ready)
    loop YMODEM
        ESP->>STM: SOH [BLOCK] [1024 bytes] CRC
        STM-->>ESP: ACK
    end
    ESP->>STM: EOT
    STM->>FLASH: Flash firmware
    STM->>STM: Verify checksum
    STM->>STM: Jump to app
```

---

## 8. Project Timeline

### 8.1 Development Phases

| Phase | Milestone | Status |
|-------|-----------|--------|
| 1 | System architecture, requirements | ✅ Complete |
| 2 | Hardware design, schematic | 🔄 In Progress |
| 3 | STM32 firmware core | ⏳ Pending |
| 4 | Balancing algorithm | ⏳ Pending |
| 5 | ESP32 gateway | ⏳ Pending |
| 6 | HMI integration | ⏳ Pending |
| 7 | OTA implementation | ⏳ Pending |
| 8 | Testing, validation | ⏳ Pending |

---

## 9. Team & Contacts

| Role | Responsibility |
|------|----------------|
| Hardware Lead | Schematic, PCB design |
| Firmware Lead | STM32/ESP32 development |
| System Architect | Architecture, integration |

---

## 10. Quick Links

| Resource | Path |
|----------|------|
| **Developer Reference** | [CLAUDE.md](../CLAUDE.md) |
| System Architecture | [system-architecture.md](system-architecture.md) |
| Hardware Overview | [hw-overview.md](hw-overview.md) |
| Firmware Overview | [fw-overview.md](fw-overview.md) |
| **Balancing Documents** | [](../02-balancing/) |
| Safety Rules | [](../06-safety/safety-rules.md) |

---

## Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial document |

---

*Document type: High-Level Overview*
*Owner: Solution Architect*
