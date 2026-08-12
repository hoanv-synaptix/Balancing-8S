#ifndef BLC_V41_OBSERVER_H
#define BLC_V41_OBSERVER_H

#include <stdbool.h>
#include <stdint.h>

#include "blc_v4_observer.h"

#define BLC_V41_EMA_DENOM                    1000L
#define BLC_V41_Q_ALPHA_PERMILLE             125L
#define BLC_V41_IMPROVEMENT_ALPHA_PERMILLE   125L
#define BLC_V41_RESPONSE_ALPHA_PERMILLE      250L

typedef struct
{
    bool initialized;
    uint32_t valid_count;
    uint32_t rejected_count;
    int64_t q_ema_mA_us;
    int32_t improvement_ema_mv;
    int64_t response_ema_x1e9;
    int32_t response_min_x1e9;
    int32_t response_max_x1e9;
    uint32_t last_pulse_id;
    uint32_t last_learning_flags;
    bool quality_valid;
} BLC_V41_Observer_t;

void BLC_V41_Init(void);
void BLC_V41_Reset(void);
void BLC_V41_ProcessRecord(const BLC_V4_PulseRecord_t *record);
const BLC_V41_Observer_t *BLC_V41_GetStatus(void);

#endif /* BLC_V41_OBSERVER_H */
