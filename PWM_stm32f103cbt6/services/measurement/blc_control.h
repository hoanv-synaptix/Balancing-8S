#ifndef BLC_CONTROL_H
#define BLC_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "bms_data.h"

#define BLC_CONTROL_CELL_COUNT       NUM_CELLS
#define BLC_ADC_SETTLE_MS            1u
#define BLC_INTER_ROUTE_DEADTIME_MS  10u
#define BLC_BALANCE_TIMEOUT_MS       5000u

/* Temporary bring-up mode: exercise Cell1 through the complete BLC route
 * sequence. Set to 0 when returning to ADC scan operation. */
#ifndef BLC_ROUTE_TEST_ENABLED
#define BLC_ROUTE_TEST_ENABLED       1
#endif

#define BLC_ROUTE_TEST_OFF_TIME_MS   BLC_INTER_ROUTE_DEADTIME_MS
#define BLC_ROUTE_TEST_ON_TIME_MS    2000u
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
    BLC_CONTROL_SCAN_SELECT = 0,
    BLC_CONTROL_SCAN_WAIT_ROUTE,
    BLC_CONTROL_SCAN_SETTLE,
    BLC_CONTROL_SCAN_ADC_START,
    BLC_CONTROL_SCAN_SAMPLE,
    BLC_CONTROL_SCAN_NEXT,
    BLC_CONTROL_SCAN_WAIT_INTER_ROUTE,
    BLC_CONTROL_SCAN_EVALUATE,
    BLC_CONTROL_BALANCE_WAIT_READY,
    BLC_CONTROL_BALANCING,
    BLC_CONTROL_BALANCE_STOP,
    BLC_CONTROL_ROUTE_TEST_START,
    BLC_CONTROL_ROUTE_TEST_WAIT_READY,
    BLC_CONTROL_ROUTE_TEST_RUN,
    BLC_CONTROL_ROUTE_TEST_WAIT_IDLE,
    BLC_CONTROL_FAULT
} BLC_ControlState_t;

typedef struct
{
    BLC_ControlState_t state;
    uint32_t state_started_ms;
    uint32_t balance_started_ms;
    uint16_t cell_raw[BLC_CONTROL_CELL_COUNT];
    uint16_t min_raw;
    uint16_t max_raw;
    uint16_t delta_raw;
    uint16_t target_raw;
    uint8_t scan_index;
    uint8_t target_index;
    uint8_t max_index;
    uint8_t route_test_target_cell;
    uint8_t pending_route_test_cell;
    uint32_t adc_error_count;
} BLC_Control_t;

void BLC_Control_Init(void);
void BLC_Control_Process(uint32_t now_ms);
bool BLC_Control_RequestRouteTestCell(uint8_t target_cell);
const BLC_Control_t *BLC_Control_GetState(void);

/* Pure evaluation helper used by both runtime logic and host automation. */
bool BLC_Control_EvaluateRaw(const uint16_t cell_raw[BLC_CONTROL_CELL_COUNT],
                             uint16_t *min_raw,
                             uint16_t *max_raw,
                             uint16_t *delta_raw,
                             uint8_t *min_index,
                             uint8_t *max_index);

#endif /* BLC_CONTROL_H */
