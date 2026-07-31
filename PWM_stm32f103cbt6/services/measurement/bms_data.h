#ifndef BMS_DATA_H
#define BMS_DATA_H

#include <stdint.h>
#include <stdbool.h>

#define NUM_CELLS       8
#define NUM_EXTERNAL_NTC 8

/* BMS state machine */
typedef enum {
    BMS_STATE_INIT = 0,
    BMS_STATE_IDLE,
    BMS_STATE_BALANCING,
    BMS_STATE_FAULT
} bms_state_t;

/* Fault flags */
#define FAULT_OV     (1 << 0)   // Overvoltage
#define FAULT_UV     (1 << 1)   // Undervoltage
#define FAULT_OT     (1 << 2)   // Overtemperature (external)
#define FAULT_OB_OT  (1 << 3)   // Overtemperature (onboard)
#define FAULT_OC     (1 << 4)   // Overcurrent (DCDC)
#define FAULT_DCDC   (1 << 5)   // DCDC error

/* User-adjustable settings (persisted to flash) */
typedef struct __attribute__((packed)) {
    uint16_t voltage_diff_threshold;   // x100 mV  (e.g. 50 = 0.05V)
    uint16_t balance_current_ma;      // x1 mA    (e.g. 2000 = 2.0A)
    uint16_t overtemp_threshold;       // x1 °C    (e.g. 55 = 55°C)
    uint16_t overvoltage_threshold;    // x100 mV  (e.g. 4250 = 4.25V/cell)
    uint16_t undervoltage_threshold;   // x100 mV  (e.g. 3000 = 3.00V/cell)
    uint16_t oc_threshold_ma;          // x1 mA
    uint8_t  enabled_cells;             // bitmask: bit N = 1 → cell N enabled
    uint8_t  reserved[3];
    uint32_t crc;                       // CRC32 of above fields
} settings_t;

/* Live BMS data */
typedef struct {
    /* ADC readings (raw) */
    uint16_t adc_cell_voltage[NUM_CELLS];   // raw ADC value
    uint16_t adc_cell_vr[NUM_CELLS];         // raw ADC value
    uint16_t adc_dcdc_voltage;               // raw ADC value
    int16_t  adc_dcdc_current;               // raw ADC value (signed)
    int16_t  adc_external_ntc[NUM_EXTERNAL_NTC];
    int16_t  adc_onboard_ntc;

    /* Processed values */
    uint16_t cell_voltage_mv[NUM_CELLS];     // mV
    uint16_t cell_resistance_mohm[NUM_CELLS]; // mΩ
    int16_t  cell_temp_x10[NUM_CELLS];        // °C × 10
    int16_t  board_temp_x10;                   // °C × 10
    uint16_t dcdc_voltage_mv;                 // mV
    int16_t  dcdc_current_ma;                 // mA

    /* Derived */
    uint16_t pack_voltage_mv;                 // total pack mV
    uint16_t cell_voltage_max_mv;
    uint16_t cell_voltage_min_mv;
    uint16_t cell_voltage_diff_mv;            // max - min, mV
    int16_t  cell_temp_max;                   // °C × 10
    uint8_t  cell_max_idx;
    uint8_t  cell_temp_max_idx;

    /* State */
    bms_state_t state;
    uint8_t     fault_flags;
    uint8_t     balancing_channels;            // bitmask: bit N = 1 → cell N balancing

    /* Settings */
    settings_t settings;
} bms_data_t;

extern volatile bms_data_t g_bms;

/* Tick flags set by timer ISRs */
extern volatile uint32_t g_tick_10ms;
extern volatile uint32_t g_tick_100ms;
extern volatile uint32_t g_tick_1s;

#endif // BMS_DATA_H
