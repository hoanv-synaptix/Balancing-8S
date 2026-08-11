#ifndef BMS_DATA_H
#define BMS_DATA_H

#include <stdint.h>
#include <stdbool.h>

#define NUM_CELLS 8

typedef enum {
    BMS_STATE_INIT = 0,
    BMS_STATE_IDLE,
    BMS_STATE_BALANCING,
    BMS_STATE_FAULT
} bms_state_t;

#define FAULT_OV     (1 << 0)
#define FAULT_UV     (1 << 1)
#define FAULT_OT     (1 << 2)
#define FAULT_OB_OT  (1 << 3)
#define FAULT_OC     (1 << 4)
#define FAULT_DCDC   (1 << 5)

typedef struct {
    uint16_t adc_cell_voltage[NUM_CELLS];
    uint16_t adc_dcdc_voltage;
    int16_t  adc_dcdc_current;
    int16_t  adc_onboard_ntc;

    uint16_t cell_voltage_mv[NUM_CELLS];
    uint16_t cell_resistance_mohm[NUM_CELLS];
    int16_t  cell_temp_x10[NUM_CELLS];
    int16_t  board_temp_x10;
    uint16_t dcdc_voltage_mv;
    int16_t  dcdc_current_ma;

    uint16_t pack_voltage_mv;
    uint16_t cell_voltage_max_mv;
    uint16_t cell_voltage_min_mv;
    uint16_t cell_voltage_diff_mv;
    int16_t  cell_temp_max;
    uint8_t  cell_max_idx;
    uint8_t  cell_temp_max_idx;

    bms_state_t state;
    uint8_t     fault_flags;
    uint8_t     balancing_channels;
} bms_data_t;

extern volatile bms_data_t g_bms;

extern volatile uint32_t g_tick_10ms;
extern volatile uint32_t g_tick_100ms;
extern volatile uint32_t g_tick_1s;

#endif
