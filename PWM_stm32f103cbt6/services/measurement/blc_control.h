#ifndef BLC_CONTROL_H
#define BLC_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

#include "bms_data.h"
#include "blc_ir.h"
#include "blc_ntc.h"
#include "dcdc_config.h"

#define BLC_CONTROL_CELL_COUNT       DCDC_BLC_CELL_COUNT
#define BLC_ADC_SETTLE_MS            DCDC_BLC_ADC_SETTLE_TIME_MS
#define BLC_ADC_SAMPLE_INTERVAL_MS   10UL                         /* ADC poll interval while converting */
#define BLC_INTER_ROUTE_DEADTIME_MS  DCDC_BLC_ROUTE_STEP_INTERVAL_MS  /* Relay Break-Before-Make deadtime */
#define BLC_MEASUREMENT_TIMEOUT_MS   500UL
#define BLC_BALANCE_TIME_MIN_MS      10UL
#define BLC_BALANCE_TIME_MAX_MS      6000000UL
#define BLC_BALANCE_DEFAULT_TIME_MS  30000UL
#define BLC_BALANCE_RELAX_TIME_MS    3000UL
#define BLC_BALANCE_RELAX_TIME_MIN_MS 10UL
#define BLC_BALANCE_RELAX_TIME_MAX_MS 60000UL
#define BLC_BALANCE_EN_TO_PWM_DELAY_MS 100UL
#define BLC_BALANCE_RECOVERY_COOLDOWN_MS 3000UL
#define BLC_BALANCE_CYCLE_COOLDOWN_MS    30000UL
#define BLC_BALANCE_MAX_RECOVERY_RETRIES 5U
#define BLC_AUTO_START_DELAY_MS          2000UL
#define BLC_SCAN_AUTO_MIN_INTERVAL_MS 1000UL
#define BLC_SCAN_AUTO_MAX_INTERVAL_MS 60000UL
#define BLC_ADC_MAX_COUNT            DCDC_ADC_RESOLUTION_COUNTS

#ifndef BLC_MANUAL_MEASUREMENT_ENABLED
#define BLC_MANUAL_MEASUREMENT_ENABLED 1
#endif
#define BLC_CELL_ADC_RAW_MIN         DCDC_BLC_CELL_RAW_MIN
#define BLC_CELL_ADC_RAW_MAX         DCDC_BLC_CELL_RAW_MAX

/* Bring-up mode: with no battery installed, all routes may legitimately
 * measure near zero. Never start balancing while the complete scan remains
 * below this level. */
#ifndef BLC_EMPTY_PACK_MAX_RAW
#define BLC_EMPTY_PACK_MAX_RAW       DCDC_BLC_EMPTY_PACK_MAX_RAW
#endif

/* Legacy compile-time fallback. Runtime control uses delta_threshold_mv. */
#ifndef BLC_DELTA_THRESHOLD_RAW
#define BLC_DELTA_THRESHOLD_RAW      DCDC_BLC_DELTA_THRESHOLD_RAW
#endif

#define BLC_OPERATION_MODE_MANUAL    0U
#define BLC_OPERATION_MODE_AUTO      1U

#ifndef BLC_OPERATION_MODE
#define BLC_OPERATION_MODE            BLC_OPERATION_MODE_AUTO
#endif

#if (BLC_OPERATION_MODE != BLC_OPERATION_MODE_MANUAL) && \
    (BLC_OPERATION_MODE != BLC_OPERATION_MODE_AUTO)
#error "BLC_OPERATION_MODE must be MANUAL or AUTO"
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
    BLC_CONTROL_BALANCE_ROUTE_START,
    BLC_CONTROL_BALANCE_WAIT_ROUTE,
    BLC_CONTROL_BALANCE_PRE_PWM_DELAY,
    BLC_CONTROL_BALANCE_ANSW_HIGH,
    BLC_CONTROL_BALANCE_ANSW_POST_DELAY,
    BLC_CONTROL_BALANCE_RUN,
    BLC_CONTROL_BALANCE_POWER_STOP,
    BLC_CONTROL_BALANCE_WAIT_POWER_OFF,
    BLC_CONTROL_BALANCE_ROUTE_STOP,
    BLC_CONTROL_BALANCE_RELAX,
    BLC_CONTROL_BALANCE_IR_ANSW_HIGH,
    BLC_CONTROL_BALANCE_IR_ANSW_POST_DELAY,
    BLC_CONTROL_BALANCE_IR_WAIT_SAMPLE,
    BLC_CONTROL_BALANCE_IR_POWER_STOP,
    BLC_CONTROL_BALANCE_IR_WAIT_POWER_OFF,
    BLC_CONTROL_BALANCE_RECOVERY,
    BLC_CONTROL_BALANCE_COMPLETE,
    BLC_CONTROL_FAULT
} BLC_ControlState_t;

typedef struct
{
    BLC_ControlState_t state;
    uint32_t state_started_ms;
    uint32_t balance_started_ms;
    uint32_t balance_time_ms;
    uint32_t balance_config_time_ms;
    uint32_t balance_relax_time_ms;
    uint32_t balance_relax_started_ms;
    uint32_t ir_pulse_started_ms;
    uint32_t balance_elapsed_ms;
    uint32_t scan_count;
    uint32_t scan_generation;
    uint16_t cell_raw[BLC_CONTROL_CELL_COUNT];
    uint16_t cell_voltage_mv[BLC_CONTROL_CELL_COUNT];
    uint8_t cell_valid_mask;
    uint16_t min_raw;
    uint16_t max_raw;
    uint16_t delta_raw;
    uint16_t delta_threshold_mv;
    uint8_t target_index;
    uint8_t max_index;
    uint8_t measurement_channel;
    uint8_t pending_measurement_channel;
    uint32_t adc_next_sample_ms;
    bool measurement_stop_requested;
    bool scan_active;
    bool scan_auto;
    uint32_t scan_auto_interval_ms;
    uint32_t scan_auto_next_ms;
    bool measurement_auto;
    uint8_t measurement_auto_channel;
    uint32_t measurement_auto_interval_ms;
    uint32_t measurement_auto_next_ms;
    bool balance_active;
    bool balance_stop_requested;
    bool ir_measurement_started;
    bool ir_measurement_done;
    bool ir_route_held;
    bool route_stop_for_scan;
    bool route_stop_for_complete;
    bool startup_ir_pending;
    bool startup_ir_scan_active;
    bool route_stop_for_startup_ir;
    bool route_stop_for_suspend;    /* Set by Suspend(); tells ROUTE_STOP to return to MEAS_IDLE */
    bool ir_scan_is_post_balance;
    bool balance_cycle_had_pulse;
    bool ntc_scan_pending;
    uint32_t ntc_scan_baseline_generation;
    bool auto_scan_pending;
    bool resume_after_scan;
    bool recovery_cycle_cooldown;
    bool recovery_scan_pending;
    uint8_t recovery_retry_count;
    uint32_t recovery_started_ms;
    uint32_t auto_next_scan_ms;
    bool waiting_power_safe;
    uint32_t adc_error_count;
    uint32_t route_error_count;
    uint16_t ir_loaded_raw[BLC_IR_SAMPLE_COUNT];
    int32_t ir_current_ma[BLC_IR_SAMPLE_COUNT];
    uint8_t ir_sample_count;
    uint32_t ir_flags;
} BLC_Control_t;

void BLC_Control_Init(void);
void BLC_Control_Process(uint32_t now_ms);
bool BLC_Control_RequestMeasurementCell(uint8_t channel);
bool BLC_Control_RequestMeasurementAuto(uint8_t channel, uint32_t interval_ms);
bool BLC_Control_RequestMeasurementStop(void);
bool BLC_Control_RequestScan(void);
bool BLC_Control_RequestScanAuto(uint32_t interval_ms);
bool BLC_Control_RequestScanAutoStop(void);
bool BLC_Control_RequestBalanceStart(uint32_t balance_time_ms);
bool BLC_Control_RequestBalanceStop(void);
bool BLC_Control_SetBalanceConfig(uint32_t balance_time_ms,
                                  uint32_t delta_threshold_mv,
                                  uint32_t relax_time_ms);
bool BLC_Control_SetBalanceRelaxTimeMs(uint32_t relax_time_ms);
bool BLC_Control_SetDeltaThresholdMv(uint32_t threshold_mv);
bool BLC_Control_SetIrConfig(uint32_t gain_x10, uint32_t min_current_ma);
bool BLC_Control_SetNtcConfig(uint32_t r25_ohm, uint32_t beta);
bool BLC_Control_RequestNtcScan(void);
bool BLC_Control_RequestEnable(bool enable);
bool BLC_Control_RequestPwm(bool enable);
void BLC_Control_Suspend(void);
const BLC_Control_t *BLC_Control_GetState(void);

/* Pure evaluation helper used by both runtime logic and host automation. */
bool BLC_Control_EvaluateRaw(const uint16_t cell_raw[BLC_CONTROL_CELL_COUNT],
                             uint16_t *min_raw,
                             uint16_t *max_raw,
                             uint16_t *delta_raw,
                             uint8_t *min_index,
                             uint8_t *max_index);

#endif /* BLC_CONTROL_H */
