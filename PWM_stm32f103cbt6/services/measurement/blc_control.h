#ifndef BLC_CONTROL_H
#define BLC_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "bms_data.h"

#define BLC_CONTROL_CELL_COUNT       NUM_CELLS
#define BLC_ADC_SETTLE_MS            10u
#define BLC_ADC_SAMPLE_INTERVAL_MS   10u
#define BLC_INTER_ROUTE_DEADTIME_MS  10u
#define BLC_BALANCE_TIMEOUT_MS       5000u
#define BLC_ADC_MAX_COUNT            4095u
/* Vadc = Vcell * 0.0866, represented as 866 / 10000. */
#define BLC_CELL_SENSE_GAIN_NUM      866u
#define BLC_CELL_SENSE_GAIN_DEN      10000u

#ifndef BLC_MANUAL_MEASUREMENT_ENABLED
#define BLC_MANUAL_MEASUREMENT_ENABLED 1
#endif
#define BLC_CELL_ADC_RAW_MIN         0u
#define BLC_CELL_ADC_RAW_MAX         4094u

/* Bring-up mode: with no battery installed, all routes may legitimately
 * measure near zero. Never start balancing while the complete scan remains
 * below this level. */
#ifndef BLC_EMPTY_PACK_MAX_RAW
#define BLC_EMPTY_PACK_MAX_RAW       100u
#endif

/* This is deliberately a raw-ADC setting.  The repository does not yet
 * contain the cell-divider ratio, so converting 50 mV at the cell to ADC
 * counts here would be unsafe. Calibrate this value on the assembled board. */
#ifndef BLC_DELTA_THRESHOLD_RAW
#define BLC_DELTA_THRESHOLD_RAW      62u
#endif

typedef enum
{
    BLC_CONTROL_MEAS_IDLE = 0,
    BLC_CONTROL_MEAS_SELECT,
    BLC_CONTROL_MEAS_WAIT_ROUTE,
    BLC_CONTROL_MEAS_SETTLE,
    BLC_CONTROL_MEAS_ADC_START,
    BLC_CONTROL_MEAS_SAMPLE,
    BLC_CONTROL_MEAS_HOLD,
    BLC_CONTROL_MEAS_CLEAR,
    BLC_CONTROL_MEAS_WAIT_IDLE,
    BLC_CONTROL_FAULT
} BLC_ControlState_t;

typedef struct
{
    BLC_ControlState_t state;
    uint32_t state_started_ms;
    uint32_t balance_started_ms;
    uint16_t cell_raw[BLC_CONTROL_CELL_COUNT];
    uint16_t cell_voltage_mv[BLC_CONTROL_CELL_COUNT];
    uint16_t min_raw;
    uint16_t max_raw;
    uint16_t delta_raw;
    uint16_t target_raw;
    uint8_t scan_index;
    uint8_t target_index;
    uint8_t max_index;
    uint8_t measurement_channel;
    uint8_t pending_measurement_channel;
    uint32_t adc_next_sample_ms;
    bool measurement_stop_requested;
    uint32_t adc_error_count;
} BLC_Control_t;

void BLC_Control_Init(void);
void BLC_Control_Process(uint32_t now_ms);
bool BLC_Control_RequestMeasurementCell(uint8_t channel);
bool BLC_Control_RequestMeasurementStop(void);
bool BLC_Control_RequestEnable(bool enable);
bool BLC_Control_RequestPwm(bool enable);
const BLC_Control_t *BLC_Control_GetState(void);

/* Pure evaluation helper used by both runtime logic and host automation. */
bool BLC_Control_EvaluateRaw(const uint16_t cell_raw[BLC_CONTROL_CELL_COUNT],
                             uint16_t *min_raw,
                             uint16_t *max_raw,
                             uint16_t *delta_raw,
                             uint8_t *min_index,
                             uint8_t *max_index);

#endif /* BLC_CONTROL_H */
