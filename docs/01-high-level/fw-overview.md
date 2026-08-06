# Firmware Overview - Tổng quan Firmware

## 1. Firmware Architecture Overview

### 1.1 Dual-MCU Architecture

```mermaid
graph TB
    subgraph "STM32F103CBT6 - Real-time Controller"
        subgraph "Application Layer"
            APP[Main Application]
            BAL[Balancing Manager]
            HMI[HMI Manager]
            SAF[Safety Monitor]
        end
        subgraph "HAL Layer"
            HAL_ADC[ADC HAL]
            HAL_TIM[TIM HAL]
            HAL_SPI[SPI HAL]
            HAL_UART[UART HAL]
        end
    end

    subgraph "ESP32-C3 - Gateway"
        subgraph "Application Layer"
            GATEWAY[Gateway App]
            MQTT[MQTT Client]
            WEB[Web Server]
            OTA[OTA Manager]
        end
        subgraph "ESP-IDF Layer"
            IDF_WIFI[WIFI Stack]
            IDF_NVS[NVS Storage]
            IDF_NET[Network Stack]
        end
    end

    subgraph "Communication"
        UART1[UART1<br/>115200 N81]
        YMODEM[YMODEM<br/>Protocol]
    end

    APP --> HAL_ADC
    APP --> HAL_TIM
    APP --> HAL_SPI
    APP --> HAL_UART
    APP --> BAL
    APP --> HMI
    APP --> SAF

    GATEWAY --> IDF_WIFI
    GATEWAY --> IDF_NVS
    GATEWAY --> IDF_NET
    GATEWAY --> MQTT
    GATEWAY --> WEB
    GATEWAY --> OTA

    UART1 <-->|Serial| APP
    UART1 <-->|Serial| GATEWAY
    YMODEM -->|OTA| APP
    GATEWAY -.->|Trigger| YMODEM
```

### 1.2 Architecture Rationale

| Aspect | STM32F103 | ESP32-C3 |
|--------|-----------|----------|
| **Priority** | Real-time control | Connectivity |
| **OS** | Baremetal/HAL | FreeRTOS |
| **Loop time** | 10ms (critical) | 1s (non-critical) |
| **Safety** | Hardware watchdog | Software watchdog |
| **Update frequency** | Rarely | On-demand |

**Decision:** Phân tách rõ ràng giữa real-time control (STM32) và connectivity (ESP32) để đảm bảo safety và maintainability.

---

## 2. STM32F103 Application Architecture

### 2.1 Module Structure

```mermaid
graph TB
    subgraph "Main Loop (10ms)"
        TICK[Tick Handler]
        ADQ[Data Acquisition]
        BAL[Balancing Control]
        HMI[HMI Update]
        SAF[Safety Check]
    end

    subgraph "Background Tasks"
        COMM[Communication<br/>UART/Protocol]
        DEBUG[Debug Handler]
    end

    subgraph "Drivers"
        ADC_DRV[ADC Driver]
        PWM_DRV[PWM Driver]
        SPI_DRV[SPI Driver]
        GPIO_DRV[GPIO Driver]
    end

    subgraph "Data Layer"
        SENSORS[Sensor Data]
        STATUS[System Status]
        CONFIG[Configuration]
    end

    TICK --> ADQ
    ADQ --> SENSORS
    SENSORS --> BAL
    SENSORS --> SAF
    BAL --> PWM_DRV
    BAL --> SPI_DRV
    SENSORS --> HMI
    HMI --> UART_DRV[UART Driver]
    SAF --> STATUS
    COMM --> STATUS
    DEBUG --> UART_DRV
```

### 2.2 Main Loop Timing

```mermaid
sequenceDiagram
    participant TMR as Timer (10ms)
    participant ADC as ADC Task
    participant BAL as Balance Task
    participant HMI as HMI Task
    participant SAF as Safety Task

    loop Every 10ms
        TMR->>ADC: Trigger
        ADC->>ADC: Read V_CELL, V_RC
        ADC->>ADC: Read DCDC V/I
        ADC-->>BAL: Data ready

        BAL->>BAL: Calculate balance needs
        BAL->>SPI: Update 74HC595
        BAL->>PWM: Adjust duty cycle

        SAF->>SAF: Check limits
        SAF->>SAF: Check temperature

        Note over TMR,HMI: Every 100ms
        TMR->>HMI: Trigger
        HMI->>ADC: Request NTC data
        HMI->>HMI: Format VP data
        HMI->>UART: Send to DWIN
    end
```

### 2.3 Module Responsibilities

| Module | Responsibility | Public API |
|--------|---------------|------------|
| **adc_manager** | ADC acquisition, calibration | `adc_init()`, `adc_read_cell()`, `adc_read_ntc()` |
| **balance_manager** | Balancing algorithm, sequence | `bal_init()`, `bal_update()`, `bal_set_cell()` |
| **hmi_manager** | DWIN protocol, VP update | `hmi_init()`, `hmi_update()` |
| **safety_monitor** | Limit checking, fault handling | `safety_init()`, `safety_check()` |
| **pwm_manager** | DCDC, Boost PWM control | `pwm_init()`, `pwm_set_duty()` |
| **config_manager** | Persistent configuration | `config_init()`, `config_load()` |

---

## 3. ESP32-C3 Gateway Architecture

### 3.1 Component Structure

```mermaid
graph TB
    subgraph "Application Layer"
        GW[Gateway Main]
        WIFI[WiFi Manager]
        MQTT[MQTT Client]
        WEB[Web Server<br/>(Mongoose)]
        OTA[OTA Cloud]
        STM32_OTA[STM32 OTA<br/>(YMODEM)]
    end

    subgraph "Storage"
        NVS[NVS<br/>Config Storage]
        SPIFFS[SPIFFS<br/>Firmware Cache]
    end

    subgraph "Network"
        HTTPS[HTTPS Client]
        WS[WebSocket]
    end

    subgraph "Communication"
        UART1[UART1<br/>↔ STM32]
        WIFI_NIC[WiFi NIC]
    end

    GW --> WIFI
    GW --> NVS
    GW --> MQTT
    GW --> WEB
    GW --> OTA
    GW --> STM32_OTA

    OTA --> HTTPS
    OTA --> SPIFFS
    MQTT --> WIFI_NIC
    WEB --> WS
    STM32_OTA --> UART1
```

### 3.2 Data Flow

```mermaid
sequenceDiagram
    participant STM32 as STM32F103
    participant ESP32 as ESP32-C3
    participant CLOUD as Cloud Server
    participant USER as User

    loop Every 1 hour (configurable)
        ESP32->>CLOUD: GET /ota-manifest.json
        CLOUD-->>ESP32: Manifest with version
        ESP32->>ESP32: Compare version
        alt New version available
            ESP32->>CLOUD: Download firmware
            CLOUD-->>ESP32: Firmware binary
            ESP32->>ESP32: Verify SHA256
            ESP32->>ESP32: Store in SPIFFS
        end
    end

    USER->>ESP32: OTA command (MQTT/HTTP)
    ESP32->>STM32: Trigger OTA mode
    STM32->>ESP32: ACK + ready
    ESP32->>STM32: YMODEM transfer
    STM32->>ESP32: Verify + ACK
    STM32->>STM32: Flash + reboot

    loop Telemetry
        STM32->>ESP32: Periodic data
        ESP32->>CLOUD: MQTT publish
    end
```

### 3.3 Component Responsibilities

| Component | Responsibility | Port/Protocol |
|-----------|---------------|---------------|
| **gateway_app** | Main init, task management | - |
| **gateway_wifi** | WiFi station/AP mode | 802.11 |
| **gateway_mqtt** | Remote commands, telemetry | MQTT/8883 |
| **gateway_web** | Config UI, local control | HTTP/80 |
| **ota_cloud** | ESP32 firmware OTA | HTTPS |
| **stm32_ota** | STM32 serial OTA | YMODEM/UART1 |
| **gateway_storage** | NVS config management | - |

---

## 4. Communication Protocols

### 4.1 STM32 ↔ ESP32 UART Protocol

```mermaid
graph LR
    subgraph "Frame Structure"
        PRE[Preamble<br/>0x55 0xAA]
        CMD[Command<br/>1 byte]
        LEN[Length<br/>1 byte]
        DATA[Data<br/>N bytes]
        CRC[CRC8<br/>1 byte]
    end

    subgraph "Commands"
        GET_TELE[GET_TELEMETRY<br/>0x01]
        SET_CONFIG[SET_CONFIG<br/>0x02]
        OTA_START[OTA_START<br/>0x10]
        OTA_DATA[OTA_DATA<br/>0x11]
        GET_STATUS[GET_STATUS<br/>0x20]
    end
```

| Command | Direction | Description |
|---------|-----------|-------------|
| 0x01 | STM32→ESP32 | Telemetry data |
| 0x02 | ESP32→STM32 | Configuration update |
| 0x10 | ESP32→STM32 | Start STM32 OTA |
| 0x11 | ESP32→STM32 | OTA data packet |
| 0x20 | ESP32→STM32 | Get system status |

### 4.2 DWIN HMI Protocol

Frame format MCU→DWIN:
```
5A A5 [len] 82 [VP_H] [VP_L] [data...]
```

| Field | Bytes | Description |
|-------|-------|-------------|
| Preamble | 2 | 5A A5 |
| Length | 1 | Data length |
| Command | 1 | 0x82 = Write VP |
| VP High | 1 | VP address high byte |
| VP Low | 1 | VP address low byte |
| Data | N | Variable data |

### 4.3 YMODEM Protocol (STM32 OTA)

```mermaid
sequenceDiagram
    participant BL as Bootloader
    participant ESP as ESP32

    Note over BL,ESP: Initialization
    ESP->>BL: 0x55 (sync)
    BL->>ESP: 'C' (ready for receive)

    Note over BL,ESP: File Transfer
    ESP->>BL: SOH [BLOCK 1] [1024 data] CRC
    BL->>ESP: ACK + 'C'
    ESP->>BL: SOH [BLOCK 2] [1024 data] CRC
    BL->>ESP: ACK + 'C'
    Note over BL,ESP: ... repeat ...

    Note over BL,ESP: Completion
    ESP->>BL: EOT
    BL->>ESP: ACK
    BL->>BL: Flash verification
    BL->>BL: Jump to app
```

---

## 5. Data Structures

### 5.1 Telemetry Data (STM32 → ESP32)

```c
typedef struct {
    uint16_t cell_voltages[8];    // x100: 1265 = 12.65V
    int16_t  cell_temps[8];       // x10: 330 = 33.0°C
    uint16_t cell_resistance[8];  // x10: 114 = 11.4mΩ
    uint16_t v_dcdc;              // DCDC voltage
    int16_t  i_dcdc;             // DCDC current
    uint8_t  balance_active;     // Bitmask of active cells
    uint16_t voltage_diff;        // Max - Min voltage
    uint8_t  status;              // System status flags
} telemetry_t;
```

### 5.2 Configuration (ESP32 ↔ STM32)

```c
typedef struct {
    uint16_t balance_current_ma;     // Target balance current (mA)
    uint16_t voltage_diff_threshold;   // Voltage diff to start balancing (mV)
    int16_t  overtemp_limit;          // Temperature limit (°C)
    uint16_t overvolt_threshold;       // Over-voltage limit (mV)
    uint16_t undervolt_threshold;     // Under-voltage limit (mV)
    uint8_t  ota_enable;              // OTA enable flag
} config_t;
```

---

## 6. State Machines

### 6.1 System State Machine (STM32)

```mermaid
stateDiagram-v2
    [*] --> INIT : Power on
    INIT --> STANDBY : Init complete
    STANDBY --> RUNNING : Enable
    RUNNING --> BALANCING : Delta V > threshold
    BALANCING --> RUNNING : Balance complete
    RUNNING --> FAULT : Error detected
    FAULT --> STANDBY : Fault cleared
    FAULT --> SHUTDOWN : Critical fault
    SHUTDOWN --> [*] : Power off

    RUNNING --> STANDBY : Disable
    BALANCING --> STANDBY : Disable
```

### 6.2 OTA State Machine (ESP32 → STM32)

```mermaid
stateDiagram-v2
    [*] --> IDLE
    IDLE --> CHECK : Timer/Command
    CHECK --> DOWNLOAD : New version
    CHECK --> IDLE : No update
    DOWNLOAD --> VERIFY : Downloaded
    DOWNLOAD --> IDLE : Download failed
    VERIFY --> TRIGGER : SHA256 OK
    VERIFY --> IDLE : Verify failed
    TRIGGER --> TRANSFER : STM32 ready
    TRANSFER --> COMPLETE : All blocks sent
    TRANSFER --> IDLE : Transfer failed
    COMPLETE --> IDLE : Reboot success
```

---

## 7. Memory Layout

### 7.1 STM32 Flash

| Region | Address | Size | Purpose |
|--------|---------|------|---------|
| Bootloader | 0x08000000 | 16 KB | Boot + OTA recovery |
| Application | 0x08004000 | ~96 KB | Main firmware |
| Config | 0x0801E000 | 8 KB | Persistent config |

### 7.2 ESP32 Flash Partition

| Partition | Size | Purpose |
|-----------|------|---------|
| ota_0 | 1 MB | Active firmware |
| ota_1 | 1 MB | OTA download target |
| spiffs | 1 MB | HMI assets, logs |
| nvs | 32 KB | Configuration |

---

## 8. Build System

### 8.1 STM32 Build

```mermaid
graph LR
    SRC[Source Files] --> CMake[CMake + Ninja]
    CMake --> OBJ[Object Files]
    OBJ --> LINK[Linker]
    LINK --> ELF[*.elf]
    ELF --> BIN[*.bin]
    ELF --> HEX[*.hex]
```

**Build command:**
```bash
cd PWM_stm32f103cbt6
cmake --preset Debug
cmake --build --preset Debug
```

### 8.2 ESP32 Build

```mermaid
graph LR
    SRC[Source Files] --> IDF[ESP-IDF v5.1]
    IDF --> BUILD[Build System]
    BUILD --> PART[Partition Table]
    PART --> BIN[*.bin]
```

**Build command:**
```bash
cd ESP32_Gateway
idf.py build
```

---

## 9. Related Documents

| Document | Description |
|----------|-------------|
| [ESP32 Gateway](../04-firmware/esp32-gateway.md) | Chi tiết ESP32 architecture |
| [STM32 Architecture](../04-firmware/stm32-architecture.md) | Chi tiết STM32 app |
| [Bootloader](../04-firmware/bootloader.md) | Bootloader specification |
| [Communication](../04-firmware/communication.md) | Protocol details |
| [Cloud OTA](../05-interfaces/cloud-ota.md) | OTA flow chi tiết |
| [HMI Interface](../05-interfaces/hmi-interface.md) | DWIN protocol |

---

## 10. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial document |

---

*Document type: Solution Architecture - Firmware*
*Owner: Solution Architect*
