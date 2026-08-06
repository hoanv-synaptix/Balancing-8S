# Balancing Sequence - Trình tự điều khiển 74HC595

> **⚠️ CRITICAL WARNING: ĐÂY LÀ TÀI LIỆU BẮT BUỘC PHẢI TUÂN THỦ!**
>
> **VI PHẠM SEQUENCE CÓ THỂ GÂY HƯ HỎNG PHẦN CỨNG VÀ NGUY HIỂM VỀ ĐIỆN!**

---

## 1. Tổng quan

### 1.1 Mục đích

Tài liệu này mô tả **chính xác** trình tự bit cần gửi đến 2x 74HC595 để:
- **Chọn cell** (ODD hoặc EVEN) nhằm đo điện áp
- **Enable DCDC** để bắt đầu cân bằng (Pack → Cell Min)

### 1.2 Cảnh báo quan trọng

```
⚠️  PHẢI tuân theo sequence: IDLE → Step1 → Step2 → Step3 → Step4 → END
⚠️  KHÔNG ĐƯỢC bỏ qua bất kỳ bước nào
⚠️  TẤT CẢ các trường hợp khác (ngoài ODD/EVEN selection) ĐỀU KHÔNG ĐƯỢC PHÉP
⚠️  PHẢI tuân theo thứ tự: L → H_EVEN → H_ODD → EN (L trước, H sau)
```

---

## 2. 74HC595 Bit Mapping

### 2.1 Tổ chức thanh ghi (từ Excel)

```
┌────────────────────────────────────────────────────────────────────────────┐
│                        16-BIT SHIFT REGISTER                               │
├────────────────────────────────┬───────────────────────────────────────────┤
│         74HC595 #1             │           74HC595 #2                     │
├────────────────────────────────┴───────────────────────────────────────────┤
│                                                                             │
│  b15  b14  b13  b12  b11  b10  b9   b8  │  b7   b6   b5   b4   b3  b2 b1 b0  │
│   ↓    ↓    ↓    ↓    ↓    ↓    ↓    ↓  │   ↓    ↓    ↓    ↓    ↓   ↓  ↓  ↓   │
│  Q0   Q1   Q2   Q3   Q4   Q5   Q6   Q7  │  Q0   Q1   Q2   Q3   Q4  Q5 Q6 Q7  │
│ Cell0 Cell1 Cell2 Cell3 Cell4 Cell5 Cell6 Cell7 │ Cell8  L_EVEN L_ODD H_EVEN H_ODD  EN  x   x   │
│                                                                             │
└───────────────────────────────────────────────────────────────────────────┴─────────────────────────────────┘
```

### 2.2 Bit Description

| Bit | HC595# | Q | Signal Name | Description |
|-----|--------|---|-------------|-------------|
| b0 | #2 | Q0 | Cell8 | Cell 8 select |
| b1 | #2 | Q1 | L_EVEN | **LOW side EVEN** - bật trước cho EVEN cells |
| b2 | #2 | Q2 | L_ODD | **LOW side ODD** - bật trước cho ODD cells |
| b3 | #2 | Q3 | H_EVEN | **HIGH side EVEN** - bật sau L cho EVEN cells |
| b4 | #2 | Q4 | H_ODD | **HIGH side ODD** - bật sau H_EVEN cho ODD cells |
| b5 | #2 | Q5 | EN | **ENABLE** - bật DCDC để cân bằng |
| b6 | #2 | Q6 | x | Reserved |
| b7 | #2 | Q7 | x | Reserved |
| b8 | #1 | Q0 | Cell 0 | Cell 0 select |
| b9 | #1 | Q1 | Cell 1 | Cell 1 select (ODD) |
| b10 | #1 | Q2 | Cell 2 | Cell 2 select (EVEN) |
| b11 | #1 | Q3 | Cell 3 | Cell 3 select (ODD) |
| b12 | #1 | Q4 | Cell 4 | Cell 4 select (EVEN) |
| b13 | #1 | Q5 | Cell 5 | Cell 5 select (ODD) |
| b14 | #1 | Q6 | Cell 6 | Cell 6 select (EVEN) |
| b15 | #1 | Q7 | Cell 7 | Cell 7 select (ODD) |

---

## 3. Trình tự chọn Cell

### 3.1 Quy luật bắt buộc

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                          THỨ TỰ BẬT BIT                                   │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  1. L bit (L_EVEN hoặc L_ODD) ──► 2. H_EVEN ──► 3. H_ODD ──► 4. EN       │
│     (bật trước)   (bật sau)      (bật sau)      (bật cuối)                  │
│                                                                              │
│  ⚠️  L trước, H sau, EN cuối cùng                                            │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

### 3.2 Sơ đồ trạng thái

```mermaid
stateDiagram-v2
    [*] --> IDLE : Power on / Reset
    IDLE --> STEP1 : Start selection
    STEP1 --> STEP2 : Wait 10ms
    STEP2 --> STEP3 : Wait 10ms
    STEP3 --> STEP4 : Wait 10ms
    STEP4 --> END : (V_CELL readable)
    END --> IDLE : Deselect / Stop
    END --> [*] : Power off
```

---

## 4. Chi tiết Sequence

### 4.1 CELL 1 (ODD) - Cell 1, 3, 5, 7

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                         CELL 1 (ODD) SELECTION                               │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  Quy luật: L_ODD → H_EVEN → H_ODD → EN                                    │
│                                                                              │
│  Cell 1 bits: b15=1, b14=1 (trong HC595#1)                                │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

| Step | HC595#1 | HC595#2 | Binary #2 | Action | Delay |
|------|---------|---------|-----------|--------|-------|
| **IDLE** | 0x00 | 0x00 | 00000000 | All OFF | - |
| **Step1** | 0x00 | **0x20** | 00**1**00000 | **L_ODD=1** | 10ms |
| **Step2** | **0xC0** | **0x30** | 00**1**10000 | +H_EVEN=1, Cell1 | 10ms |
| **Step3** | 0xC0 | **0x38** | 001**1**1000 | +H_ODD=1, Read V_CELL | 10ms |
| **Step4** | 0xC0 | **0x78** | 0**1**111000 | +EN=1, **DCDC ON** | - |

**Chi tiết từng bước:**

```
IDLE:
  Byte1 = 0x00 = 00000000
  Byte2 = 0x00 = 00000000

Step1:
  Byte1 = 0x00 = 00000000
  Byte2 = 0x20 = 00100000
          └──┬───┘
          L_ODD = 1

Step2:
  Byte1 = 0xC0 = 11000000  (Cell1 = b15+b14)
  Byte2 = 0x30 = 00110000
          └───┬───┘
          H_EVEN = 1

Step3:
  Byte1 = 0xC0 = 11000000
  Byte2 = 0x38 = 00111000
          └───┬───┘
          H_ODD = 1  ← V_CELL đọc được tại đây

Step4:
  Byte1 = 0xC0 = 11000000
  Byte2 = 0x78 = 01111000
          └──┬───┘
          EN = 1  ← DCDC ENABLED
```

---

### 4.2 CELL 2 (EVEN) - Cell 2, 4, 6, 8

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                         CELL 2 (EVEN) SELECTION                              │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  Quy luật: L_EVEN → H_EVEN → H_ODD → EN                                    │
│                                                                              │
│  Cell 2 bits: b13=1, b12=1 (trong HC595#1)                                │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

| Step | HC595#1 | HC595#2 | Binary #2 | Action | Delay |
|------|---------|---------|-----------|--------|-------|
| **IDLE** | 0x00 | 0x00 | 00000000 | All OFF | - |
| **Step1** | 0x00 | **0x10** | 000**1**0000 | **L_EVEN=1** | 10ms |
| **Step2** | **0x30** | **0x30** | 001**1**0000 | +H_EVEN=1, Cell2 | 10ms |
| **Step3** | 0x30 | **0x38** | 001**1**1000 | +H_ODD=1, Read V_CELL | 10ms |
| **Step4** | 0x30 | **0x78** | 0**1**111000 | +EN=1, **DCDC ON** | - |

**Chi tiết từng bước:**

```
IDLE:
  Byte1 = 0x00 = 00000000
  Byte2 = 0x00 = 00000000

Step1:
  Byte1 = 0x00 = 00000000
  Byte2 = 0x10 = 00010000
          └──┬───┘
          L_EVEN = 1

Step2:
  Byte1 = 0x30 = 00110000  (Cell2 = b13+b12)
  Byte2 = 0x30 = 00110000
          └───┬───┘
          H_EVEN = 1

Step3:
  Byte1 = 0x30 = 00110000
  Byte2 = 0x38 = 00111000
          └───┬───┘
          H_ODD = 1  ← V_CELL đọc được tại đây

Step4:
  Byte1 = 0x30 = 00110000
  Byte2 = 0x78 = 01111000
          └──┬───┘
          EN = 1  ← DCDC ENABLED
```

---

### 4.3 Bảng tổng hợp

| Cell Type | Step1 (L) | Step2 (H+L+Cell) | Step3 (H_ODD) | Step4 (+EN) |
|-----------|-----------|-------------------|---------------|-------------|
| **ODD** (1,3,5,7) | 0x20 | 0x30 | 0x38 | 0x78 |
| **EVEN** (2,4,6,8) | 0x10 | 0x30 | 0x38 | 0x78 |

**Byte1 mapping cho Cell:**
| Cell | Byte1 (Hex) | Bits |
|------|-------------|------|
| Cell 0 | 0x01 | b8 |
| Cell 1 | 0xC0 | b15+b14 |
| Cell 2 | 0x30 | b13+b12 |
| Cell 3 | 0x0C | b11+b10 |
| Cell 4 | 0x03 | b9+b8 |
| Cell 5 | 0xC0 | b15+b14 |
| Cell 6 | 0x30 | b13+b12 |
| Cell 7 | 0x0C | b11+b10 |

---

## 5. Timing Requirements

```
┌─────────────────────────────────────────────────────────────────────────────┐
│                            TIMING DIAGRAM                                   │
├─────────────────────────────────────────────────────────────────────────────┤
│                                                                              │
│  IDLE ───────┐                                                              │
│               │                                                              │
│  Step1 ───────┤ 10ms                                                        │
│               │                                                              │
│  Step2 ───────┤ 10ms                                                        │
│               │                                                              │
│  Step3 ───────┤ 10ms ──► V_CELL READY (per Excel: "V Cell can be read")   │
│               │                                                              │
│  Step4 ───────┤ 10ms ──► Routing complete (EN = 1 for Balance)           │
│               │                                                              │
│  END ─────────┴──── (stay until deselect)                                   │
│                                                                              │
│  ⚠️  IMPORTANT: HC595 sequence is for MEASUREMENT only.                     │
│      Balancing decision is SEPARATE:                                         │
│      1. Measure all 8 cells via this sequence (400ms total)                │
│      2. Calculate ΔV = Vmax - Vmin                                           │
│      3. If ΔV > threshold: enable balancing for cells above average         │
│      4. Enable balancing via hc595_set_balancing_en() + DCDC_Start()       │
│                                                                              │
└─────────────────────────────────────────────────────────────────────────────┘
```

---

## 6. SPI Configuration

| Parameter | Value |
|-----------|-------|
| Clock | 1 MHz (max 25MHz for 74HC595) |
| Mode | SPI Mode 0 (CPOL=0, CPHA=0) |
| Bit Order | MSB First |
| CS | GPIO controlled (PA15) |

---

## 7. Sample Code

```c
// ============================================================
// BALANCING SEQUENCE - 74HC595 CONTROL
// ============================================================

// Timing
#define BLC_STEP_DELAY_MS    10

// State machine
typedef enum {
    BLC_STATE_IDLE = 0,
    BLC_STATE_STEP1,
    BLC_STATE_STEP2,
    BLC_STATE_STEP3,
    BLC_STATE_STEP4,
    BLC_STATE_END
} blc_state_t;

// Cell types
typedef enum {
    CELL_TYPE_ODD = 0,   // Cell 1, 3, 5, 7
    CELL_TYPE_EVEN        // Cell 2, 4, 6, 8
} cell_type_t;

// ============================================================
// SEQUENCE DATA - Byte2 values
// ============================================================

// ODD cells (1, 3, 5, 7): L_ODD → H_EVEN → H_ODD → EN
const uint8_t blc_seq_odd[BLC_STATE_END + 1] = {
    0x00,   // IDLE
    0x20,   // STEP1: L_ODD = 1
    0x30,   // STEP2: + H_EVEN + Cell
    0x38,   // STEP3: + H_ODD (V_CELL readable)
    0x78    // STEP4: + EN (DCDC ON)
};

// EVEN cells (2, 4, 6, 8): L_EVEN → H_EVEN → H_ODD → EN
const uint8_t blc_seq_even[BLC_STATE_END + 1] = {
    0x00,   // IDLE
    0x10,   // STEP1: L_EVEN = 1
    0x30,   // STEP2: + H_EVEN + Cell
    0x38,   // STEP3: + H_ODD (V_CELL readable)
    0x78    // STEP4: + EN (DCDC ON)
};

// Cell 1-7 mask (Byte1 values)
const uint8_t cell_mask[8] = {
    0x01,   // Cell 0: b8
    0xC0,   // Cell 1: b15+b14
    0x30,   // Cell 2: b13+b12
    0x0C,   // Cell 3: b11+b10
    0x03,   // Cell 4: b9+b8
    0xC0,   // Cell 5: b15+b14
    0x30,   // Cell 6: b13+b12
    0x0C    // Cell 7: b11+b10
};

// ============================================================
// FUNCTIONS
// ============================================================

void blc_send_sequence(uint8_t cell, blc_state_t state) {
    uint8_t byte1, byte2;
    cell_type_t type;

    // Determine cell type (ODD or EVEN)
    type = (cell % 2 == 1) ? CELL_TYPE_ODD : CELL_TYPE_EVEN;

    // Get Byte1 (cell mask)
    byte1 = cell_mask[cell];

    // Get Byte2 based on cell type and state
    if (type == CELL_TYPE_ODD) {
        byte2 = blc_seq_odd[state];
    } else {
        byte2 = blc_seq_even[state];
    }

    // For Step2: Add cell bit to Byte2 (L_EVEN/L_ODD already set)
    if (state == BLC_STATE_STEP2) {
        // Cell mask already applied to Byte1, Byte2 already correct
    }

    // SPI transfer
    spi_transfer(byte1, byte2);

    // Delay between steps
    if (state < BLC_STATE_END) {
        delay_ms(BLC_STEP_DELAY_MS);
    }
}

uint16_t blc_measure_cell(uint8_t cell) {
    uint16_t voltage;

    // Step 1-3: Selection sequence
    blc_send_sequence(cell, BLC_STATE_STEP1);
    blc_send_sequence(cell, BLC_STATE_STEP2);
    blc_send_sequence(cell, BLC_STATE_STEP3);

    // Read V_CELL at Step3
    voltage = adc_read_voltage();

    return voltage;
}

void blc_enable_balancing(uint8_t cell) {
    uint8_t byte1, byte2;
    cell_type_t type;

    type = (cell % 2 == 1) ? CELL_TYPE_ODD : CELL_TYPE_EVEN;
    byte1 = cell_mask[cell];

    // Step4: EN = 1
    byte2 = 0x78;  // All control bits + EN

    spi_transfer(byte1, byte2);

    // Enable DCDC PWM
    pwm_enable_dcdc();
}

void blc_disable_balancing(void) {
    // Back to IDLE
    spi_transfer(0x00, 0x00);

    // Disable DCDC PWM
    pwm_disable_dcdc();
}
```

---

## 8. Troubleshooting

### 8.1 Common Issues

| Symptom | Possible Cause | Solution |
|---------|---------------|----------|
| V_CELL không đọc được | Chưa đủ Step 1-3 | Kiểm tra sequence đầy đủ |
| DCDC không bật | EN bit = 0 | Verify Step4 Byte2 = 0x78 |
| MOSFET nóng bất thường | Sai sequence | Tuân thủ L→H→EN |
| Balancing không hoạt động | Byte2 sai cho cell type | ODD dùng 0x20, EVEN dùng 0x10 |

### 8.2 Verification Checklist

- [ ] Đã tuân thủ đúng thứ tự: IDLE → Step1 → Step2 → Step3 → Step4 → END
- [ ] Đã delay 10ms giữa mỗi step
- [ ] Đã phân biệt ODD (0x20) và EVEN (0x10) cho Step1
- [ ] Đã verify Byte2 Step4 = 0x78 (EN = 1)
- [ ] Đã kiểm tra V_CELL đọc được ở Step3

---

## 9. Revision History

| Version | Date | Author | Changes |
|---------|------|--------|---------|
| 1.0 | 2026-07-01 | SA | Initial document |
| 1.1 | 2026-07-01 | SA | Corrected sequence: L→H→EN, Cell1=ODD, Cell2=EVEN |

---

*Document type: Technical Specification - CRITICAL*
*Owner: Solution Architect*
*Status: MANDATORY TO FOLLOW*
