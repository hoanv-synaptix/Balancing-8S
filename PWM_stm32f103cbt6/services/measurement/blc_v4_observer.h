#ifndef BLC_V4_OBSERVER_H
#define BLC_V4_OBSERVER_H

#include <stdbool.h>
#include <stdint.h>

#include "dcdc_current.h"

#define BLC_V4_TARGET_MARGIN_MV 10U
#define BLC_V4_REFERENCE_SHIFT_MAX_MV 20L

typedef enum
{
    BLC_V4_IDLE = 0,
    BLC_V4_PULSE_ARMED,
    BLC_V4_WAIT_POST_SCAN,
    BLC_V4_EVALUATE
} BLC_V4_State_t;

typedef enum
{
    BLC_V4_FLAG_NONE = 0U,
    BLC_V4_FLAG_ADC_INVALID = (1UL << 0),
    BLC_V4_FLAG_ROUTE_FAULT = (1UL << 1),
    BLC_V4_FLAG_DCDC_FAULT = (1UL << 2),
    BLC_V4_FLAG_OVP_OCP = (1UL << 3),
    BLC_V4_FLAG_REVERSE_CURRENT = (1UL << 4),
    BLC_V4_FLAG_DECAY_TIMEOUT = (1UL << 5),
    BLC_V4_FLAG_SCAN_INVALID = (1UL << 6),
    BLC_V4_FLAG_REFERENCE_SHIFT = (1UL << 7),
    BLC_V4_FLAG_NON_POSITIVE_Q = (1UL << 8)
} BLC_V4_Flag_t;

typedef struct
{
    uint32_t pulse_id;
    uint32_t before_scan_generation;
    uint32_t after_scan_generation;
    uint8_t target_cell;
    int32_t vref_before_mv;
    int32_t vtarget_locked_mv;
    int32_t vcell_before_mv;
    int32_t error_before_mv;
    DCDC_ChargeSnapshot_t charge;
    uint32_t pulse_time_ms;
    int32_t vcell_after_mv;
    int32_t vref_after_mv;
    int32_t delta_vref_mv;
    int32_t error_after_mv;
    int32_t improvement_mv;
    bool response_valid;
    uint32_t learning_flags;
} BLC_V4_PulseRecord_t;

void BLC_V4_Init(void);
bool BLC_V4_Prepare(uint8_t target_cell,
                    const uint16_t *cell_voltage_mv,
                    uint8_t valid_mask,
                    uint32_t scan_generation);
void BLC_V4_PulseStart(void);
void BLC_V4_PulseStop(void);
void BLC_V4_MarkInvalid(uint32_t flags);
void BLC_V4_Abort(uint32_t flags);
void BLC_V4_OnScanComplete(const uint16_t *cell_voltage_mv,
                           uint8_t valid_mask,
                           uint32_t scan_generation);
const BLC_V4_PulseRecord_t *BLC_V4_GetRecord(void);
BLC_V4_State_t BLC_V4_GetState(void);

#endif /* BLC_V4_OBSERVER_H */
