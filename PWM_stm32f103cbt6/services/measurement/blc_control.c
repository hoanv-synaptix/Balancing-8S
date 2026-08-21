#include "blc_control.h"

#include "adc.h"
#include "blc_service.h"
#include "board_ntc.h"
#include "dwin.h"
#include "logger.h"
#include "main.h"
#include "dcdc_power.h"
#include "blc_v4_observer.h"
#include "blc_v41_observer.h"
#include "blc_ir.h"
#include "dcdc_current.h"
#include "relay.h"

static BLC_Control_t s_control;
static uint32_t s_relay_ntc_generation;
static void enter_fault(void);
static bool request_measurement_cell(uint8_t channel, bool allow_auto);
static void begin_balance_recovery(uint32_t now_ms);
static bool thermal_safety_ready(bool log_reason);
static bool measurement_start_conditions_ready(void);
static bool balance_start_conditions_ready(void);
static bool cell_scan_valid(void);
static DCDC_RuntimeConfig_t s_ir_saved_dcdc_config;
static bool s_ir_dcdc_config_saved;

#define BLC_THERMAL_DEBOUNCE_MS     3000UL
#define BLC_THERMAL_HYSTERESIS_X10  50

static uint32_t s_thermal_overtemp_start_ms = 0;
static bool s_thermal_tripped = false;

static bool prepare_ir_dcdc_config(void)
{
    DCDC_RuntimeConfig_t config;

    if (s_ir_dcdc_config_saved) {
        return true;
    }
    if (!DCDC_PowerGetConfig(&config)) {
        return false;
    }
    s_ir_saved_dcdc_config = config;
    if (config.current_max_ma < (int32_t)BLC_IR_TEST_CURRENT_MA) {
        config.current_max_ma = (int32_t)BLC_IR_TEST_CURRENT_MA;
    }
    config.current_setpoint_ma = (int32_t)BLC_IR_TEST_CURRENT_MA;
    if (!DCDC_PowerSetConfig(&config)) {
        return false;
    }
    s_ir_dcdc_config_saved = true;
    LOGI("BLCIR", "DCDC IR current target=%umA\r\n",
         (unsigned)BLC_IR_TEST_CURRENT_MA);
    return true;
}

static bool restore_ir_dcdc_config(void)
{
    if (!s_ir_dcdc_config_saved) {
        return true;
    }
    if (!DCDC_PowerSetConfig(&s_ir_saved_dcdc_config)) {
        return false;
    }
    s_ir_dcdc_config_saved = false;
    LOGI("BLCIR", "DCDC balance current config restored\r\n");
    return true;
}

static bool ir_scan_start_ready(void)
{
    DCDC_PowerStatus_t dcdc = {0};
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    return DWIN_IsConfigApplied() && adc_is_vdda_valid() &&
           cell_scan_valid() && route != NULL &&
           BLC_GetOwner(route) == BLC_OWNER_NONE && BLC_IsIdle(route) &&
           DCDC_PowerGetStatus(&dcdc) && dcdc.state == DCDC_STATE_IDLE &&
           dcdc.mode == DCDC_MODE_CC_CV && dcdc.fault == DCDC_FAULT_NONE &&
           !dcdc.protection_lockout;
}

static bool balance_sequence_active(void)
{
    return s_control.balance_active ||
           (s_control.state >= BLC_CONTROL_BALANCE_ROUTE_START &&
            s_control.state <= BLC_CONTROL_BALANCE_RECOVERY);
}

static void schedule_next_auto_scan(uint32_t now_ms)
{
#if BLC_OPERATION_MODE == BLC_OPERATION_MODE_AUTO
    s_control.auto_next_scan_ms = now_ms + s_control.balance_relax_time_ms;
#else
    (void)now_ms;
#endif
}

static void begin_balance_recovery(uint32_t now_ms)
{
    if (s_control.state == BLC_CONTROL_BALANCE_RECOVERY) return;

    if (s_control.recovery_retry_count < UINT8_MAX) {
        ++s_control.recovery_retry_count;
    }
    s_control.recovery_cycle_cooldown =
        s_control.recovery_retry_count >= BLC_BALANCE_MAX_RECOVERY_RETRIES;
    s_control.recovery_started_ms = now_ms;
    s_control.balance_stop_requested = false;
    s_control.scan_active = false;
    s_control.waiting_power_safe = false;
    s_control.auto_scan_pending = false;
    s_control.resume_after_scan = false;
    BLC_Service_ForceSafeState();
    HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
    BLC_V4_Abort(BLC_V4_FLAG_DCDC_FAULT | BLC_V4_FLAG_ROUTE_FAULT);
    s_control.balance_active = true;
    s_control.state_started_ms = now_ms;
    s_control.state = BLC_CONTROL_BALANCE_RECOVERY;
    LOGW("BLC", "recovery start retry=%u cooldown=%lums\r\n",
         (unsigned)s_control.recovery_retry_count,
         (unsigned long)(s_control.recovery_cycle_cooldown
             ? BLC_BALANCE_CYCLE_COOLDOWN_MS
             : BLC_BALANCE_RECOVERY_COOLDOWN_MS));
}

static uint32_t ir_pulse_id(void)
{
    const BLC_V4_PulseRecord_t *record = BLC_V4_GetRecord();
    return (record != NULL) ? record->pulse_id : 0U;
}

static bool ir_capture_loaded(void)
{
    s_control.ir_sample_count = 0U;
    for (uint8_t i = 0U; i < BLC_IR_SAMPLE_COUNT; ++i) {
        DCDC_CurrentSample_t current_sample = {0};
        const uint32_t now_us = HAL_GetTick() * 1000UL;
        if (!ADC_VrcInjectedRead(&s_control.ir_loaded_raw[i])) {
            s_control.ir_flags |= BLC_IR_FLAG_LOADED_ADC;
            return false;
        }
        if (!dcdc_current_get_sample(&current_sample) ||
            !current_sample.valid ||
            (now_us >= current_sample.timestamp_us &&
             now_us - current_sample.timestamp_us >
             DCDC_ADC_STALE_TIMEOUT_US)) {
            s_control.ir_flags |= BLC_IR_FLAG_CURRENT_INVALID;
            if (current_sample.valid) {
                s_control.ir_flags |= BLC_IR_FLAG_CURRENT_STALE;
            }
            return false;
        }
        s_control.ir_current_ma[i] = current_sample.current_ma;
        s_control.ir_sample_count++;
    }
    return true;
}

static void ir_evaluate_and_log(uint32_t now_ms)
{
    const uint8_t cell = (uint8_t)(s_control.target_index + 1U);
    const BLC_IrRecord_t *record;

    BLC_Ir_Evaluate(cell, s_control.ir_loaded_raw, s_control.ir_current_ma,
                    s_control.ir_sample_count,
                    adc_get_vdd_uv(), now_ms, ir_pulse_id(),
                    s_control.ir_flags);
    record = BLC_Ir_GetRecord(cell);
    if (record != NULL) {
             LOGI("BLCIR", "cell=%u valid=%u r=%ld/%ldmOhm load=%umV "
             "i=%ldmA span=%umV samples=%u flags=0x%08lx\r\n",
             (unsigned)cell, record->valid ? 1U : 0U,
              (long)record->resistance_mohm,
              (long)record->resistance_filtered_mohm,
             (unsigned)record->vrc_loaded_mv,
             (long)record->current_ma,
             (unsigned)record->vrc_span_mv,
             (unsigned)record->sample_count,
             (unsigned long)record->flags);
    }
}

static bool manual_power_off(void)
{
#if DCDC_BLC_LEGACY_DIRECT_PWM_ENABLED
    if (BLC_Service_SetManualPwm(false) != BLC_OK ||
        BLC_Service_SetMeasurementEnable(false) != BLC_OK) {
        enter_fault();
        return false;
    }
#else
    /* Product mode owns PWM through DCDC_Power.  Measurement stop must not
     * call the legacy BLC PWM adapter, because that adapter is intentionally
     * disabled and would turn a normal UART '0' into a false fault. */
    if (BLC_Service_SetMeasurementEnable(false) != BLC_OK) {
        enter_fault();
        return false;
    }
#endif
    return true;
}

static bool elapsed(uint32_t now_ms, uint32_t start_ms, uint32_t delay_ms)
{
    return (uint32_t)(now_ms - start_ms) >= delay_ms;
}

static bool deadline_reached(uint32_t now_ms, uint32_t deadline_ms)
{
    return (int32_t)(now_ms - deadline_ms) >= 0;
}

static bool service_faulted(void)
{
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    return (route == NULL) ||
           (BLC_GetState(route) == BLC_STATE_FAULT) ||
           (BLC_GetFaultReason(route) != BLC_FAULT_NONE);
}

static uint8_t full_cell_mask(void)
{
    return (uint8_t)((1u << BLC_CONTROL_CELL_COUNT) - 1u);
}

static bool cell_scan_valid(void)
{
    return s_control.cell_valid_mask == full_cell_mask();
}

static bool balance_power_sequence_active(void)
{
    return s_control.state >= BLC_CONTROL_BALANCE_ROUTE_START &&
           s_control.state < BLC_CONTROL_BALANCE_RECOVERY;
}

static bool startup_ir_scan_valid(void)
{
    for (uint8_t cell = 1U; cell <= BLC_CONTROL_CELL_COUNT; ++cell) {
        const BLC_IrRecord_t *record = BLC_Ir_GetRecord(cell);
        if (record == NULL || !record->valid) {
            return false;
        }
    }
    return true;
}

static void request_ntc_full_scan(void)
{
    s_control.ntc_scan_baseline_generation = BLC_Ntc_GetScanGeneration();
    s_control.ntc_scan_pending = true;
    if (BLC_Ntc_RequestFullScan()) {
        LOGI("BLCNTC", "full scan requested generation=%lu\r\n",
             (unsigned long)s_control.ntc_scan_baseline_generation);
    }
}

static bool cell_ntc_scan_ready(void)
{
    const uint32_t generation = BLC_Ntc_GetScanGeneration();
    if (s_control.ntc_scan_pending &&
        generation <= s_control.ntc_scan_baseline_generation) {
        return false;
    }
    for (uint8_t cell = 1U; cell <= BLC_CONTROL_CELL_COUNT; ++cell) {
        const BLC_NtcRecord_t *record = BLC_Ntc_GetRecord(cell);
        if (record == NULL || !record->valid) {
            if (s_control.ntc_scan_pending &&
                generation > s_control.ntc_scan_baseline_generation) {
                (void)BLC_Ntc_RequestFullScan();
            }
            return false;
        }
    }
    if (s_control.ntc_scan_pending) {
        s_control.ntc_scan_pending = false;
        LOGI("BLCNTC", "full scan valid generation=%lu\r\n",
             (unsigned long)generation);
    }
    return true;
}

static bool thermal_safety_ready(bool log_reason)
{
    board_ntc_status_t board = {0};
    if (!board_ntc_get_status(&board) || !board.valid) {
        if (log_reason) LOGW("BLC", "auto start blocked reason=board_ntc_invalid\r\n");
        return false;
    }
    if (board.flags != BOARD_NTC_FLAG_NONE) {
        if (log_reason) LOGW("BLC", "auto start blocked reason=board_ntc_fault flags=0x%08lx\r\n", (unsigned long)board.flags);
        return false;
    }
    if (!cell_ntc_scan_ready()) {
        if (log_reason) LOGW("BLC", "auto start blocked reason=ntc_scan_pending_or_invalid\r\n");
        return false;
    }

    int16_t max_temp = board.temperature_x10;
    uint8_t max_cell = 0;

    for (uint8_t cell = 1U; cell <= BLC_CONTROL_CELL_COUNT; ++cell) {
        const BLC_NtcRecord_t *record = BLC_Ntc_GetRecord(cell);
        const uint32_t physical_flags = BLC_NTC_FLAG_ADC_ERROR | BLC_NTC_FLAG_RAW_LOW_SHORT | BLC_NTC_FLAG_RAW_HIGH_OPEN;
        if ((record->flags & physical_flags) != 0U) {
            if (log_reason) LOGW("BLC", "auto start blocked reason=ntc_fault cell=%u flags=0x%08lx\r\n", (unsigned)cell, (unsigned long)record->flags);
            return false;
        }
        if (record->temperature_x10 > max_temp) {
            max_temp = record->temperature_x10;
            max_cell = cell;
        }
    }

    uint32_t now_ms = HAL_GetTick();
    if (max_temp >= board.max_temperature_x10) {
        if (s_thermal_overtemp_start_ms == 0) {
            s_thermal_overtemp_start_ms = now_ms;
        } else if ((now_ms - s_thermal_overtemp_start_ms) >= BLC_THERMAL_DEBOUNCE_MS) {
            s_thermal_tripped = true;
        }
    } else {
        s_thermal_overtemp_start_ms = 0;
        if (max_temp <= board.max_temperature_x10 - BLC_THERMAL_HYSTERESIS_X10) {
            s_thermal_tripped = false;
        }
    }

    if (s_thermal_tripped) {
        if (log_reason) {
            LOGW("BLC", "auto start blocked reason=thermal_tripped max_temp=%ld.%ld limit=%ld.%ld (cell=%u)\r\n",
                 (long)(max_temp / 10), (long)(max_temp < 0 ? -(max_temp % 10) : max_temp % 10),
                 (long)(board.max_temperature_x10 / 10), (long)(board.max_temperature_x10 % 10),
                 (unsigned)max_cell);
        }
        return false;
    }

    return true;
}

static bool measurement_start_conditions_ready(void)
{
    if (!adc_is_vdda_valid()) {
        LOGW("BLC", "auto start blocked reason=vdda_invalid\r\n");
        return false;
    }
    if (!cell_scan_valid()) {
        LOGW("BLC", "auto start blocked reason=vcell_invalid mask=0x%02x\r\n",
             (unsigned)s_control.cell_valid_mask);
        return false;
    }
    if (!thermal_safety_ready(true)) return false;
    if (s_control.max_raw <= BLC_EMPTY_PACK_MAX_RAW) {
        LOGW("BLC", "auto start blocked reason=pack_empty raw=%u\r\n",
             (unsigned)s_control.max_raw);
        return false;
    }
    return true;
}

static bool balance_start_conditions_ready(void)
{
    DCDC_PowerStatus_t dcdc = {0};
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();
    if (!measurement_start_conditions_ready()) return false;
    if (!startup_ir_scan_valid()) {
        LOGW("BLC", "auto start blocked reason=ir_invalid\r\n");
        return false;
    }
    if (!DWIN_IsConfigApplied()) {
        LOGW("BLC", "auto start blocked reason=config_pending\r\n");
        return false;
    }
    if (route == NULL || BLC_GetOwner(route) != BLC_OWNER_NONE ||
        !BLC_IsIdle(route)) {
        LOGW("BLC", "auto start blocked reason=route_busy\r\n");
        return false;
    }
    if (!DCDC_PowerGetStatus(&dcdc) || dcdc.state != DCDC_STATE_IDLE ||
        dcdc.mode != DCDC_MODE_CC_CV || dcdc.fault != DCDC_FAULT_NONE ||
        dcdc.last_protection_fault != DCDC_FAULT_NONE ||
        dcdc.protection_lockout) {
        LOGW("BLC", "auto start blocked reason=dcdc_not_ready state=%u fault=%u lockout=%u\r\n",
             (unsigned)dcdc.state, (unsigned)dcdc.fault,
             dcdc.protection_lockout ? 1U : 0U);
        return false;
    }
    if (g_bms.cell_voltage_diff_mv <= s_control.delta_threshold_mv) {
        LOGI("BLC", "auto start blocked reason=delta_below_threshold delta=%umV threshold=%umV\r\n",
             (unsigned)g_bms.cell_voltage_diff_mv,
             (unsigned)s_control.delta_threshold_mv);
        return false;
    }
    return true;
}

static void process_relay_cell_temperature(void)
{
    board_ntc_status_t board_config = {0};
    const uint32_t generation = BLC_Ntc_GetScanGeneration();
    bool all_valid = true;
    bool overtemperature = false;
    uint8_t overtemperature_cell = 0U;
    int16_t overtemperature_value = 0;

    if (generation == s_relay_ntc_generation) return;
    s_relay_ntc_generation = generation;
    if (!board_ntc_get_status(&board_config)) return;

    for (uint8_t cell = 1U; cell <= BLC_CONTROL_CELL_COUNT; ++cell) {
        const BLC_NtcRecord_t *record = BLC_Ntc_GetRecord(cell);
        if (record == NULL || !record->valid) {
            all_valid = false;
            continue;
        }
        if (!overtemperature &&
            record->temperature_x10 >= board_config.max_temperature_x10) {
            overtemperature = true;
            overtemperature_cell = cell;
            overtemperature_value = record->temperature_x10;
        }
    }

    if (overtemperature) {
        Relay_DisconnectForCellOvertemperature();
        LOGW("RELAY", "load disconnected reason=cell_overtemperature "
                     "cell=%u temp=%ld.%ld limit=%ld.%ld\r\n",
             (unsigned)overtemperature_cell,
             (long)(overtemperature_value / 10),
             (long)(overtemperature_value < 0 ?
                 -(overtemperature_value % 10) :
                 overtemperature_value % 10),
             (long)(board_config.max_temperature_x10 / 10),
             (long)(board_config.max_temperature_x10 % 10));
        return;
    }

    if (!all_valid) {
        LOGW("RELAY", "load enable blocked ntc_scan_incomplete\r\n");
        return;
    }

    if (!Relay_IsLoadEnabled()) {
        Relay_SetLoadEnabled(true);
        LOGI("RELAY", "load re-enabled all_cells_below_limit\r\n");
    }
}

static void enter_fault(void)
{
    if (balance_sequence_active()) {
        begin_balance_recovery(HAL_GetTick());
        return;
    }
    if (s_control.state == BLC_CONTROL_FAULT) {
        return;
    }

    BLC_Service_ForceSafeState();
    HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
    BLC_V4_Abort(BLC_V4_FLAG_DCDC_FAULT | BLC_V4_FLAG_ROUTE_FAULT);
    s_control.state = BLC_CONTROL_FAULT;
    s_control.measurement_stop_requested = false;
    s_control.waiting_power_safe = false;
    s_control.scan_active = false;
    s_control.balance_active = false;
    s_control.balance_stop_requested = false;
    LOGE("BLC", "control fault adc_errors=%lu state=%u\r\n",
         (unsigned long)s_control.adc_error_count,
         (unsigned)s_control.state);
}

static void finish_cell_scan(void)
{
    uint8_t min_index = 0u;
    uint8_t max_index = 0u;

    if (!cell_scan_valid()) {
        return;
    }

    if (!BLC_Control_EvaluateRaw(s_control.cell_raw,
                                 &s_control.min_raw,
                                 &s_control.max_raw,
                                 &s_control.delta_raw,
                                 &min_index,
                                 &max_index)) {
        enter_fault();
        return;
    }

    s_control.target_index = min_index;
    s_control.max_index = max_index;
    g_bms.cell_voltage_min_mv = s_control.cell_voltage_mv[min_index];
    g_bms.cell_voltage_max_mv = s_control.cell_voltage_mv[max_index];
    g_bms.cell_voltage_diff_mv = (uint16_t)
        (g_bms.cell_voltage_max_mv - g_bms.cell_voltage_min_mv);
    g_bms.cell_max_idx = max_index;
    s_control.scan_generation++;
    BLC_V4_OnScanComplete(s_control.cell_voltage_mv,
                          s_control.cell_valid_mask,
                          s_control.scan_generation);
    if (BLC_V4_GetState() == BLC_V4_EVALUATE) {
        BLC_V41_ProcessRecord(BLC_V4_GetRecord());
    }

    LOGI("BLC", "scan complete valid=0x%02x min_cell=%u min=%umV "
         "max_cell=%u max=%umV delta=%umV\r\n",
         (unsigned)s_control.cell_valid_mask,
         (unsigned)(min_index + 1u),
         (unsigned)s_control.cell_voltage_mv[min_index],
         (unsigned)(max_index + 1u),
         (unsigned)s_control.cell_voltage_mv[max_index],
         (unsigned)g_bms.cell_voltage_diff_mv);
}

void BLC_Control_Init(void)
{
    s_control.state = BLC_CONTROL_MEAS_IDLE;
    s_control.state_started_ms = HAL_GetTick();
    s_control.balance_started_ms = 0u;
    s_control.balance_time_ms = 0u;
    s_control.balance_config_time_ms = BLC_BALANCE_DEFAULT_TIME_MS;
    s_control.balance_relax_time_ms = BLC_BALANCE_RELAX_TIME_MS;
    s_control.balance_relax_started_ms = 0u;
    s_control.ir_pulse_started_ms = 0u;
    s_control.balance_elapsed_ms = 0u;
    s_control.scan_count = 0u;
    s_control.scan_generation = 0u;
    s_control.target_index = 0u;
    s_control.max_index = 0u;
    s_control.measurement_channel = 0u;
    s_control.pending_measurement_channel = 0u;
    s_control.adc_next_sample_ms = 0u;
    s_control.measurement_stop_requested = false;
    s_control.scan_active = false;
    s_control.scan_auto = false;
    s_control.scan_auto_interval_ms = 0u;
    s_control.scan_auto_next_ms = 0u;
    s_control.measurement_auto = false;
    s_control.measurement_auto_channel = 0u;
    s_control.measurement_auto_interval_ms = 0u;
    s_control.measurement_auto_next_ms = 0u;
    BLC_V4_Init();
    BLC_V41_Init();
    BLC_Ir_Init();
    BLC_Ntc_Init();
    BLC_Ntc_SetScanIntervalMs(s_control.balance_relax_time_ms);
    s_control.balance_active = false;
    s_control.balance_stop_requested = false;
    s_control.ir_measurement_started = false;
    s_control.ir_measurement_done = false;
    s_control.ir_route_held = false;
    s_control.route_stop_for_scan = false;
    s_control.route_stop_for_complete = false;
    s_control.startup_ir_pending = true;
    s_control.startup_ir_scan_active = false;
    s_control.route_stop_for_startup_ir = false;
    s_control.route_stop_for_suspend = false;
    s_control.ir_scan_is_post_balance = false;
    s_control.balance_cycle_had_pulse = false;
    s_control.ntc_scan_pending = false;
    s_control.ntc_scan_baseline_generation = 0U;
    s_relay_ntc_generation = BLC_Ntc_GetScanGeneration();
    request_ntc_full_scan();
    s_control.cell_valid_mask = 0u;
    s_control.min_raw = 0u;
    s_control.max_raw = 0u;
    s_control.delta_raw = 0u;
    s_control.delta_threshold_mv = (uint16_t)DCDC_ConvertCellToMv(
        BLC_DELTA_THRESHOLD_RAW, adc_get_vdd_uv());
    s_control.adc_error_count = 0u;
    s_control.route_error_count = 0u;
    s_control.ir_sample_count = 0u;
    s_control.ir_flags = BLC_IR_FLAG_NONE;
    s_control.auto_scan_pending = false;
    s_control.recovery_cycle_cooldown = false;
    s_control.recovery_scan_pending = false;
    s_control.recovery_retry_count = 0U;
    s_control.recovery_started_ms = 0U;
    s_control.auto_next_scan_ms = HAL_GetTick() + BLC_AUTO_START_DELAY_MS;

    for (uint8_t i = 0u; i < BLC_CONTROL_CELL_COUNT; i++) {
        s_control.cell_raw[i] = 0u;
        s_control.cell_voltage_mv[i] = 0u;
    }
}

bool BLC_Control_RequestScan(void)
{
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL ||
        s_control.balance_active || s_control.measurement_auto ||
        s_control.state != BLC_CONTROL_MEAS_IDLE ||
        BLC_GetOwner(route) != BLC_OWNER_NONE || !BLC_IsIdle(route)) {
        return false;
    }

    s_control.cell_valid_mask = 0u;
    s_control.scan_active = true;
    s_control.measurement_channel = 1u;
    s_control.pending_measurement_channel = 0u;
    s_control.measurement_stop_requested = false;

    if (!DCDC_PowerIsSafeToMeasure()) {
        if (!DCDC_PowerRequestMeasurementGap()) {
            s_control.scan_active = false;
            return false;
        }
        s_control.pending_measurement_channel = 1u;
        s_control.waiting_power_safe = true;
        return true;
    }

    s_control.waiting_power_safe = false;
    s_control.state_started_ms = HAL_GetTick();
    s_control.state = BLC_CONTROL_MEAS_SELECT;
    return true;
}

bool BLC_Control_RequestScanAuto(uint32_t interval_ms)
{
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if (interval_ms < BLC_SCAN_AUTO_MIN_INTERVAL_MS ||
        interval_ms > BLC_SCAN_AUTO_MAX_INTERVAL_MS ||
        s_control.scan_auto || s_control.state == BLC_CONTROL_FAULT ||
        s_control.balance_active || s_control.measurement_auto ||
        route == NULL ||
        s_control.state != BLC_CONTROL_MEAS_IDLE ||
        BLC_GetOwner(route) != BLC_OWNER_NONE || !BLC_IsIdle(route)) {
        return false;
    }

    s_control.scan_auto = true;
    s_control.scan_auto_interval_ms = interval_ms;
    s_control.scan_auto_next_ms = HAL_GetTick();
    if (!BLC_Control_RequestScan()) {
        s_control.scan_auto = false;
        s_control.scan_auto_interval_ms = 0u;
        s_control.scan_auto_next_ms = 0u;
        return false;
    }

    return true;
}

bool BLC_Control_RequestScanAutoStop(void)
{
    s_control.scan_auto = false;
    s_control.scan_auto_interval_ms = 0u;
    s_control.scan_auto_next_ms = 0u;

    if (!s_control.scan_active) {
        return true;
    }

    if (s_control.state == BLC_CONTROL_MEAS_IDLE) {
        s_control.scan_active = false;
        s_control.pending_measurement_channel = 0u;
        s_control.waiting_power_safe = false;
        return true;
    }

    return BLC_Control_RequestMeasurementStop();
}

bool BLC_Control_RequestBalanceStart(uint32_t balance_time_ms)
{
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();
    DCDC_PowerStatus_t dcdc_status;

    if (balance_time_ms == 0u) {
        balance_time_ms = s_control.balance_config_time_ms;
    }
    if (balance_time_ms < BLC_BALANCE_TIME_MIN_MS ||
        balance_time_ms > BLC_BALANCE_TIME_MAX_MS ||
        route == NULL || s_control.state != BLC_CONTROL_MEAS_IDLE ||
        s_control.balance_active || s_control.scan_auto ||
        s_control.measurement_auto ||
        !cell_scan_valid() ||
        !startup_ir_scan_valid() ||
        !DCDC_PowerGetStatus(&dcdc_status) ||
        dcdc_status.state != DCDC_STATE_IDLE ||
        dcdc_status.mode != DCDC_MODE_CC_CV ||
        BLC_GetOwner(route) != BLC_OWNER_NONE || !BLC_IsIdle(route)) {
        return false;
    }

    if (s_control.max_raw <= BLC_EMPTY_PACK_MAX_RAW ||
        g_bms.cell_voltage_diff_mv <= s_control.delta_threshold_mv) {
        return false;
    }

    if (!balance_start_conditions_ready()) return false;

    s_control.balance_active = true;
    s_control.balance_stop_requested = false;
    s_control.balance_time_ms = balance_time_ms;
    s_control.balance_elapsed_ms = 0u;
    s_control.balance_cycle_had_pulse = false;
    s_control.state_started_ms = HAL_GetTick();
    s_control.state = BLC_CONTROL_BALANCE_ROUTE_START;
    LOGI("BLC", "balance start target_cell=%u delta_raw=%u delta=%umV "
         "threshold=%umV time_ms=%lu\r\n",
         (unsigned)(s_control.target_index + 1u),
         (unsigned)s_control.delta_raw,
         (unsigned)g_bms.cell_voltage_diff_mv,
         (unsigned)s_control.delta_threshold_mv,
         (unsigned long)balance_time_ms);
    return true;
}

bool BLC_Control_SetBalanceConfig(uint32_t balance_time_ms,
                                  uint32_t delta_threshold_mv,
                                  uint32_t relax_time_ms)
{
    if (balance_time_ms < BLC_BALANCE_TIME_MIN_MS ||
        balance_time_ms > BLC_BALANCE_TIME_MAX_MS ||
        delta_threshold_mv == 0u || delta_threshold_mv > UINT16_MAX ||
        relax_time_ms < BLC_BALANCE_RELAX_TIME_MIN_MS ||
        relax_time_ms > BLC_BALANCE_RELAX_TIME_MAX_MS ||
        s_control.state != BLC_CONTROL_MEAS_IDLE ||
        s_control.balance_active || s_control.scan_auto ||
        s_control.measurement_auto) {
        return false;
    }

    s_control.balance_config_time_ms = balance_time_ms;
    s_control.delta_threshold_mv = (uint16_t)delta_threshold_mv;
    s_control.balance_relax_time_ms = relax_time_ms;
    BLC_Ntc_SetScanIntervalMs(relax_time_ms);
    return true;
}

bool BLC_Control_RequestBalanceStop(void)
{
    if (!s_control.balance_active) {
        return false;
    }
    s_control.balance_stop_requested = true;
    return true;
}

bool BLC_Control_SetBalanceRelaxTimeMs(uint32_t relax_time_ms)
{
    if (relax_time_ms < BLC_BALANCE_RELAX_TIME_MIN_MS ||
        relax_time_ms > BLC_BALANCE_RELAX_TIME_MAX_MS ||
        s_control.state != BLC_CONTROL_MEAS_IDLE ||
        s_control.balance_active || s_control.scan_auto ||
        s_control.measurement_auto) {
        return false;
    }

    s_control.balance_relax_time_ms = relax_time_ms;
    BLC_Ntc_SetScanIntervalMs(relax_time_ms);
    return true;
}

bool BLC_Control_SetDeltaThresholdMv(uint32_t threshold_mv)
{
    if (threshold_mv == 0u || threshold_mv > UINT16_MAX ||
        s_control.state != BLC_CONTROL_MEAS_IDLE ||
        s_control.balance_active || s_control.scan_auto ||
        s_control.measurement_auto) {
        return false;
    }

    s_control.delta_threshold_mv = (uint16_t)threshold_mv;
    return true;
}

bool BLC_Control_SetIrConfig(uint32_t gain_x10, uint32_t min_current_ma)
{
    if (s_control.state != BLC_CONTROL_MEAS_IDLE ||
        s_control.balance_active || s_control.scan_auto ||
        s_control.measurement_auto) {
        return false;
    }

    return BLC_Ir_SetConfig(gain_x10, min_current_ma);
}

bool BLC_Control_SetNtcConfig(uint32_t r25_ohm, uint32_t beta)
{
    if (s_control.state != BLC_CONTROL_MEAS_IDLE || s_control.balance_active ||
        s_control.scan_auto || s_control.measurement_auto) return false;
    return BLC_Ntc_SetConfig(r25_ohm, beta);
}

bool BLC_Control_RequestNtcScan(void)
{
    if (s_control.state != BLC_CONTROL_MEAS_IDLE || s_control.balance_active ||
        s_control.scan_auto || s_control.measurement_auto) return false;
    return BLC_Ntc_RequestFullScan();
}

static bool request_measurement_cell(uint8_t channel, bool allow_auto)
{
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if ((channel < 1u) || (channel > BLC_CONTROL_CELL_COUNT)) {
        return false;
    }

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL ||
        s_control.balance_active || s_control.scan_auto ||
        (s_control.measurement_auto && !allow_auto)) {
        return false;
    }

    if (!DCDC_PowerIsSafeToMeasure()) {
        if (!DCDC_PowerRequestMeasurementGap()) {
            LOGW("BLC", "measurement rejected: DCDC gap unavailable\r\n");
            return false;
        }
        s_control.pending_measurement_channel = channel;
        s_control.waiting_power_safe = true;
        LOGI("BLC", "measurement pending channel=%u until DCDC safe\r\n",
             (unsigned)channel);
        return true;
    }

    if (s_control.state != BLC_CONTROL_MEAS_IDLE) {
        /* A new channel never changes HC595 directly.  Keep only the latest
         * request and let the current route complete its safe teardown. */
        if (channel == s_control.measurement_channel &&
            s_control.pending_measurement_channel == 0u) {
            return false;
        }
        if (!manual_power_off()) {
            return false;
        }
        s_control.pending_measurement_channel = channel;
        s_control.measurement_stop_requested = true;
        LOGI("BLC", "measurement switch pending active=%u next=%u\r\n",
             (unsigned)s_control.measurement_channel,
             (unsigned)channel);
        return true;
    }

    if (BLC_GetOwner(route) != BLC_OWNER_NONE || !BLC_IsIdle(route)) {
        return false;
    }

    s_control.measurement_channel = channel;
    s_control.pending_measurement_channel = 0u;
    s_control.measurement_stop_requested = false;
    s_control.state_started_ms = HAL_GetTick();
    s_control.state = BLC_CONTROL_MEAS_SELECT;
    return true;
}

bool BLC_Control_RequestMeasurementCell(uint8_t channel)
{
    return request_measurement_cell(channel, false);
}

bool BLC_Control_RequestMeasurementAuto(uint8_t channel, uint32_t interval_ms)
{
    if (channel < 1u || channel > BLC_CONTROL_CELL_COUNT ||
        interval_ms < BLC_SCAN_AUTO_MIN_INTERVAL_MS ||
        interval_ms > BLC_SCAN_AUTO_MAX_INTERVAL_MS ||
        s_control.measurement_auto || s_control.scan_auto ||
        s_control.balance_active) {
        return false;
    }

    s_control.measurement_auto = true;
    s_control.measurement_auto_channel = channel;
    s_control.measurement_auto_interval_ms = interval_ms;
    s_control.measurement_auto_next_ms = HAL_GetTick();
    if (!request_measurement_cell(channel, true)) {
        s_control.measurement_auto = false;
        s_control.measurement_auto_channel = 0u;
        s_control.measurement_auto_interval_ms = 0u;
        s_control.measurement_auto_next_ms = 0u;
        return false;
    }

    return true;
}

bool BLC_Control_RequestMeasurementStop(void)
{
    if (s_control.state == BLC_CONTROL_FAULT) {
        return false;
    }

    if (s_control.balance_active) {
        return BLC_Control_RequestBalanceStop();
    }

    s_control.measurement_auto = false;
    s_control.measurement_auto_channel = 0u;
    s_control.measurement_auto_interval_ms = 0u;
    s_control.measurement_auto_next_ms = 0u;

    if (!DCDC_PowerIsSafeToMeasure()) {
        (void)DCDC_PowerRequestMeasurementGap();
    }

    if (s_control.state == BLC_CONTROL_MEAS_IDLE) {
        s_control.pending_measurement_channel = 0u;
        s_control.waiting_power_safe = false;
        if (!manual_power_off()) {
            return false;
        }
        return true;
    }

    if (!manual_power_off()) {
        return false;
    }

    /* STOP has priority over a pending channel change. */
    s_control.pending_measurement_channel = 0u;
    s_control.waiting_power_safe = false;

    /* The active timed sequence is never aborted from UART.  The request is
     * latched and the route is cleared at the next safe boundary. */
    s_control.measurement_stop_requested = true;
    return true;
}

bool BLC_Control_RequestEnable(bool enable)
{
    BLC_Result_t result;
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL ||
        s_control.balance_active) {
        return false;
    }

    if (!enable) {
        return manual_power_off();
    }

    if (s_control.state != BLC_CONTROL_MEAS_HOLD ||
        !BLC_IsMeasurementRouteReady(route)) {
        return false;
    }

    result = BLC_Service_SetMeasurementEnable(true);
    if (result != BLC_OK && result != BLC_BUSY) {
        enter_fault();
        return false;
    }
    return result == BLC_OK;
}

bool BLC_Control_RequestPwm(bool enable)
{
    BLC_Result_t result;
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL ||
        s_control.balance_active) {
        return false;
    }

    if (!enable) {
        result = BLC_Service_SetManualPwm(false);
        if (result != BLC_OK) {
            enter_fault();
            return false;
        }
        return true;
    }

    if (s_control.state != BLC_CONTROL_MEAS_HOLD ||
        !BLC_IsMeasurementRouteReady(route) ||
        !BLC_IsMeasurementEnabled(route)) {
        return false;
    }

    result = BLC_Service_SetManualPwm(true);
    if (result != BLC_OK && result != BLC_BUSY) {
        enter_fault();
        return false;
    }
    return result == BLC_OK;
}

void BLC_Control_Process(uint32_t now_ms)
{
    uint16_t sample = 0u;
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if (route == NULL) {
        enter_fault();
        return;
    }

    if (balance_power_sequence_active() && !thermal_safety_ready(false)) {
        LOGW("BLC", "thermal safety lost during balance; recovery start\r\n");
        begin_balance_recovery(now_ms);
        return;
    }

    if (s_control.state == BLC_CONTROL_FAULT) {
        return;
    }

    if (s_control.state != BLC_CONTROL_MEAS_IDLE &&
        s_control.state != BLC_CONTROL_MEAS_HOLD &&
        s_control.state < BLC_CONTROL_BALANCE_ROUTE_START &&
        elapsed(now_ms, s_control.state_started_ms,
                BLC_MEASUREMENT_TIMEOUT_MS)) {
        LOGE("BLC", "measurement timeout state=%u channel=%u\r\n",
             (unsigned)s_control.state,
             (unsigned)s_control.measurement_channel);
        enter_fault();
        return;
    }

    switch (s_control.state) {
    case BLC_CONTROL_MEAS_IDLE:
#if BLC_OPERATION_MODE == BLC_OPERATION_MODE_AUTO
        if (!s_control.scan_active && !s_control.balance_active &&
            !s_control.measurement_auto &&
            deadline_reached(now_ms, s_control.auto_next_scan_ms)) {
            s_control.auto_scan_pending = true;
            s_control.resume_after_scan = true;
            if (!BLC_Control_RequestScan()) {
                s_control.auto_scan_pending = false;
                s_control.resume_after_scan = false;
                schedule_next_auto_scan(now_ms);
            }
        }
#endif
        if (s_control.scan_auto && !s_control.scan_active &&
            !s_control.balance_active &&
            deadline_reached(now_ms, s_control.scan_auto_next_ms)) {
            if (!BLC_Control_RequestScan()) {
                s_control.scan_auto = false;
                s_control.scan_auto_interval_ms = 0u;
                s_control.scan_auto_next_ms = 0u;
                LOGW("BLC", "auto scan stopped: scan request rejected\r\n");
            }
        }
        if (s_control.measurement_auto && !s_control.scan_active &&
            !s_control.balance_active &&
            deadline_reached(now_ms, s_control.measurement_auto_next_ms)) {
            if (!request_measurement_cell(s_control.measurement_auto_channel,
                                           true)) {
                s_control.measurement_auto = false;
                s_control.measurement_auto_channel = 0u;
                s_control.measurement_auto_interval_ms = 0u;
                s_control.measurement_auto_next_ms = 0u;
                LOGW("BLC", "auto measurement stopped: request rejected\r\n");
            }
        }
        /* UART owns the transition. A request received while DCDC was
         * running resumes only after a safe measurement gap. */
        if (s_control.waiting_power_safe &&
            s_control.pending_measurement_channel != 0u &&
            DCDC_PowerIsSafeToMeasure()) {
            s_control.measurement_channel =
                s_control.pending_measurement_channel;
            s_control.pending_measurement_channel = 0u;
            s_control.waiting_power_safe = false;
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_MEAS_SELECT;
            LOGI("BLC", "measurement gap ready channel=%u\r\n",
                 (unsigned)s_control.measurement_channel);
        }
        break;

    case BLC_CONTROL_MEAS_SELECT:
        if (s_control.measurement_stop_requested) {
            /* If the route has not started yet, replace the request without
             * creating a needless HC595 clear sequence. */
            s_control.measurement_channel =
                s_control.pending_measurement_channel;
            s_control.pending_measurement_channel = 0u;
            s_control.measurement_stop_requested = false;
            s_control.state = (s_control.measurement_channel != 0u) ?
                              BLC_CONTROL_MEAS_SELECT :
                              BLC_CONTROL_MEAS_IDLE;
            break;
        }

        if (BLC_GetOwner(route) != BLC_OWNER_NONE || !BLC_IsIdle(route)) {
            break;
        }

        {
            const BLC_Result_t result =
                BLC_Service_SelectCellForMeasurement(
                    s_control.measurement_channel);
            if (result == BLC_BUSY) {
                break;
            }
            if (result != BLC_OK) {
                enter_fault();
                break;
            }
        }

        LOGI("BLC", "measurement start channel=%u\r\n",
             (unsigned)s_control.measurement_channel);
        s_control.state = BLC_CONTROL_MEAS_WAIT_ROUTE;
        s_control.state_started_ms = now_ms;
        break;

    case BLC_CONTROL_MEAS_WAIT_ROUTE:
        if (service_faulted()) {
            enter_fault();
            break;
        }
        if (!BLC_IsMeasurementRouteReady(route)) {
            break;
        }
        if (s_control.measurement_stop_requested) {
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
            s_control.state_started_ms = now_ms;
        } else {
            s_control.state = BLC_CONTROL_MEAS_SETTLE;
            s_control.state_started_ms = now_ms;
        }
        break;

    case BLC_CONTROL_MEAS_SETTLE:
        if (s_control.measurement_stop_requested) {
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
            s_control.state_started_ms = now_ms;
            break;
        }
        if (elapsed(now_ms, s_control.state_started_ms,
                    BLC_ADC_SETTLE_MS)) {
            s_control.state = BLC_CONTROL_MEAS_ADC_START;
        }
        break;

    case BLC_CONTROL_MEAS_ADC_START:
        if (s_control.measurement_stop_requested) {
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
            s_control.state_started_ms = now_ms;
            break;
        }
        if (BLC_GetOwner(route) != BLC_OWNER_MEASUREMENT ||
            !BLC_IsMeasurementRouteReady(route)) {
            break;
        }
        if (!ADC_CellScanStart()) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        s_control.adc_next_sample_ms = now_ms;
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_MEAS_SAMPLE;
        break;

    case BLC_CONTROL_MEAS_SAMPLE:
        if (s_control.measurement_stop_requested) {
            ADC_CellScanAbort();
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
            s_control.state_started_ms = now_ms;
            break;
        }
        if (!deadline_reached(now_ms, s_control.adc_next_sample_ms)) {
            break;
        }
        {
            const ADC_CellScanStatus_t adc_status =
                ADC_CellScanProcess(&sample);
            if (adc_status == ADC_CELL_CONVERTING) {
                /* Keep an absolute schedule.  If the main loop is late, do
                 * not catch up by taking several samples back-to-back. */
                s_control.adc_next_sample_ms +=
                    BLC_ADC_SAMPLE_INTERVAL_MS;
                if (deadline_reached(now_ms, s_control.adc_next_sample_ms)) {
                    s_control.adc_next_sample_ms = now_ms +
                                                   BLC_ADC_SAMPLE_INTERVAL_MS;
                }
                break;
            }
            if (adc_status != ADC_CELL_COMPLETE) {
                s_control.adc_error_count++;
                enter_fault();
                break;
            }

            if (!s_control.measurement_stop_requested) {
                const uint8_t index =
                    (uint8_t)(s_control.measurement_channel - 1u);
                const uint16_t voltage_mv = (uint16_t)DCDC_ConvertCellToMv(sample, adc_get_vdd_uv());
                s_control.cell_raw[index] = sample;
                s_control.cell_voltage_mv[index] = voltage_mv;
                s_control.cell_valid_mask |= (uint8_t)(1u << index);
                g_bms.adc_cell_voltage[index] = sample;
                g_bms.cell_voltage_mv[index] = voltage_mv;
                LOGI("BLC", "sample channel=%u raw=%u vdda=%lumV voltage=%umV route=0x%04x\r\n",
                     (unsigned)s_control.measurement_channel,
                     (unsigned)sample,
                     (unsigned long)(adc_get_vdd_uv() / 1000u),
                     (unsigned)voltage_mv,
                     (unsigned)BLC_GetLogicalOutput(route));
                if (s_control.scan_active) {
                    if (s_control.measurement_channel <
                        BLC_CONTROL_CELL_COUNT) {
                        s_control.pending_measurement_channel =
                            (uint8_t)(s_control.measurement_channel + 1u);
                    }
                } else {
                    LOGI("BLC", "measurement hold channel=%u; send UART 0 "
                         "to clear\r\n",
                         (unsigned)s_control.measurement_channel);
                }
            }
            /* Manual measurement holds the passive route. Automated scan
             * always clears it before selecting the next cell. */
            if (s_control.scan_active || s_control.measurement_auto ||
                s_control.pending_measurement_channel != 0u) {
                s_control.state = BLC_CONTROL_MEAS_CLEAR;
                s_control.state_started_ms = now_ms;
            } else {
                s_control.state = BLC_CONTROL_MEAS_HOLD;
            }
        }
        break;

    case BLC_CONTROL_MEAS_HOLD:
        /* Hold exactly one measurement route and one completed ADC result.
         * No new ADC conversion or HC595 write is started here. */
        if (service_faulted()) {
            enter_fault();
            break;
        }
        if (s_control.measurement_stop_requested) {
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
            s_control.state_started_ms = now_ms;
        }
        break;

    case BLC_CONTROL_MEAS_CLEAR:
        if (!route->measurement_route_active) {
            s_control.state = BLC_CONTROL_MEAS_IDLE;
            break;
        }
        if (!BLC_IsMeasurementRouteReady(route)) {
            break;
        }
        {
            const BLC_Result_t result = BLC_Service_ClearMeasurementRoute();
            if (result == BLC_BUSY) {
                break;
            }
            if (result != BLC_OK) {
                enter_fault();
                break;
            }
        }
        s_control.state = BLC_CONTROL_MEAS_WAIT_IDLE;
        s_control.state_started_ms = now_ms;
        break;

    case BLC_CONTROL_MEAS_WAIT_IDLE:
        if (service_faulted()) {
            enter_fault();
            break;
        }
        if (BLC_IsIdle(route) &&
            BLC_GetOwner(route) == BLC_OWNER_NONE &&
            !route->measurement_route_active) {
            const uint8_t completed_channel = s_control.measurement_channel;
            const bool completed_scan =
                s_control.scan_active &&
                completed_channel == BLC_CONTROL_CELL_COUNT &&
                s_control.pending_measurement_channel == 0u;
            const bool completed_scan_valid = cell_scan_valid();
            const uint8_t pending_channel =
                s_control.pending_measurement_channel;

            LOGI("BLC", "measurement route cleared channel=%u\r\n",
                 (unsigned)s_control.measurement_channel);
            s_control.measurement_channel = 0u;
            s_control.pending_measurement_channel = 0u;
            s_control.measurement_stop_requested = false;
            s_control.state_started_ms = now_ms;

            if (pending_channel != 0u) {
                s_control.measurement_channel = pending_channel;
                s_control.state = BLC_CONTROL_MEAS_SELECT;
                LOGI("BLC", "measurement switch start channel=%u\r\n",
                     (unsigned)pending_channel);
            } else {
                s_control.state = BLC_CONTROL_MEAS_IDLE;
                if (s_control.measurement_auto) {
                    s_control.measurement_auto_next_ms = now_ms +
                                                         s_control.measurement_auto_interval_ms;
                }
                if (!s_control.scan_active &&
                    s_control.cell_valid_mask ==
                    (uint8_t)((1u << BLC_CONTROL_CELL_COUNT) - 1u)) {
                    finish_cell_scan();
                }
                if (completed_scan && completed_scan_valid) {
                    s_control.scan_active = false;
                    s_control.scan_count++;
                    finish_cell_scan();
                    if (s_control.recovery_scan_pending) {
                        s_control.recovery_scan_pending = false;
                        s_control.recovery_retry_count = 0U;
                        s_control.recovery_cycle_cooldown = false;
                        LOGI("BLC", "recovery scan valid=0x%02x\r\n",
                             (unsigned)s_control.cell_valid_mask);
                    }
                    if (s_control.scan_auto) {
                        s_control.scan_auto_next_ms = now_ms +
                                                     s_control.scan_auto_interval_ms;
                    }
                    if (s_control.startup_ir_pending) {
                        if (ir_scan_start_ready()) {
                            s_control.resume_after_scan = false;
                            s_control.auto_scan_pending = false;
                            s_control.balance_active = true;
                            s_control.startup_ir_scan_active = true;
                            s_control.ir_scan_is_post_balance = false;
                            s_control.target_index = 0U;
                            s_control.ir_measurement_started = false;
                            s_control.ir_measurement_done = false;
                            s_control.state = BLC_CONTROL_BALANCE_ROUTE_START;
                            LOGI("BLCIR", "startup IR scan start cell=1\r\n");
                        } else {
                            s_control.balance_active = false;
                            s_control.resume_after_scan = false;
                            s_control.auto_scan_pending = false;
                            schedule_next_auto_scan(now_ms);
                        }
                    } else if (s_control.balance_active) {
                        if (s_control.balance_stop_requested ||
                            s_control.max_raw <= BLC_EMPTY_PACK_MAX_RAW ||
                            g_bms.cell_voltage_diff_mv <=
                                s_control.delta_threshold_mv) {
                            s_control.balance_active = false;
                            s_control.state = BLC_CONTROL_BALANCE_COMPLETE;
                        } else if (balance_start_conditions_ready()) {
                            s_control.state =
                                BLC_CONTROL_BALANCE_ROUTE_START;
                        } else {
                            s_control.balance_active = false;
                            s_control.state = BLC_CONTROL_BALANCE_COMPLETE;
                            schedule_next_auto_scan(now_ms);
                        }
                    }
                    if (s_control.resume_after_scan) {
                        s_control.resume_after_scan = false;
                        s_control.auto_scan_pending = false;
                        s_control.balance_active = false;
                        if (!BLC_Control_RequestBalanceStart(0u)) {
                            schedule_next_auto_scan(now_ms);
                        }
                    }
                } else if (completed_scan) {
                    s_control.scan_active = false;
                    s_control.balance_active = false;
                    s_control.resume_after_scan = false;
                    s_control.auto_scan_pending = false;
                    s_control.recovery_scan_pending = false;
                    LOGW("BLC", "scan invalid after recovery valid=0x%02x\r\n",
                         (unsigned)s_control.cell_valid_mask);
                    schedule_next_auto_scan(now_ms);
                }
            }
        }
        break;

    case BLC_CONTROL_BALANCE_ROUTE_START:
        if (s_control.balance_stop_requested) {
            BLC_V4_Abort(BLC_V4_FLAG_ROUTE_FAULT);
            s_control.balance_active = false;
            s_control.state = BLC_CONTROL_BALANCE_COMPLETE;
            break;
        }
        if (BLC_GetOwner(route) != BLC_OWNER_NONE || !BLC_IsIdle(route)) {
            break;
        }
        if (!BLC_V4_Prepare((uint8_t)(s_control.target_index + 1u),
                            s_control.cell_voltage_mv,
                            s_control.cell_valid_mask,
                            s_control.scan_generation)) {
            LOGW("BLCV4", "pulse prepare unavailable; V3 continues\r\n");
        }
        {
            const BLC_Result_t result = BLC_Service_StartCell(
                (uint8_t)(s_control.target_index + 1u));
            if (result == BLC_BUSY) {
                break;
            }
            if (result != BLC_OK) {
                s_control.route_error_count++;
                enter_fault();
                break;
            }
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_WAIT_ROUTE;
        LOGI("BLC", "balance route start cell=%u\r\n",
             (unsigned)(s_control.target_index + 1u));
        break;

    case BLC_CONTROL_BALANCE_WAIT_ROUTE:
        if (service_faulted()) {
            s_control.route_error_count++;
            enter_fault();
            break;
        }
        if (s_control.balance_stop_requested) {
            BLC_V4_Abort(BLC_V4_FLAG_ROUTE_FAULT);
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
            break;
        }
        if (!BLC_IsReadyForPwm(route) ||
            (BLC_GetLogicalOutput(route) & BLC_BIT_EN) == 0u) {
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_PRE_PWM_DELAY;
        LOGI("BLC", "balance EN ready; pre_pwm_delay=%lums\r\n",
             (unsigned long)BLC_BALANCE_EN_TO_PWM_DELAY_MS);
        break;

    case BLC_CONTROL_BALANCE_PRE_PWM_DELAY:
        if (service_faulted()) {
            s_control.route_error_count++;
            enter_fault();
            break;
        }
        if (s_control.balance_stop_requested) {
            BLC_V4_Abort(BLC_V4_FLAG_ROUTE_FAULT);
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
            break;
        }
        if (!BLC_IsReadyForPwm(route) ||
            (BLC_GetLogicalOutput(route) & BLC_BIT_EN) == 0u) {
            break;
        }
        if (!elapsed(now_ms, s_control.state_started_ms,
                     BLC_BALANCE_EN_TO_PWM_DELAY_MS)) {
            break;
        }
        HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_SET);
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_ANSW_HIGH;
        LOGI("BLC", "answer pulse start cell=%u\r\n",
             (unsigned)(s_control.target_index + 1u));
        break;

    case BLC_CONTROL_BALANCE_ANSW_HIGH:
        if (s_control.balance_stop_requested) {
            HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
            BLC_V4_Abort(BLC_V4_FLAG_ROUTE_FAULT);
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
            break;
        }
        if (!elapsed(now_ms, s_control.state_started_ms,
                     BLC_IR_ANSW_HIGH_TIME_MS)) {
            break;
        }
        HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_ANSW_POST_DELAY;
        break;

    case BLC_CONTROL_BALANCE_ANSW_POST_DELAY:
        if (s_control.balance_stop_requested) {
            BLC_V4_Abort(BLC_V4_FLAG_ROUTE_FAULT);
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
            break;
        }
        if (!elapsed(now_ms, s_control.state_started_ms,
                     BLC_IR_POST_ANSW_DELAY_MS)) {
            break;
        }
        if (s_control.startup_ir_scan_active && !prepare_ir_dcdc_config()) {
            BLC_V4_Abort(BLC_V4_FLAG_DCDC_FAULT);
            enter_fault();
            break;
        }
        BLC_V4_PulseStart();
        if (!DCDC_PowerRequestStart()) {
            BLC_V4_Abort(BLC_V4_FLAG_DCDC_FAULT);
            enter_fault();
            break;
        }
        /* Boot and post-balance IR scans use this same CV-CC pulse.  Normal
         * balancing does not inject an IR pulse during relax. */
        s_control.ir_pulse_started_ms = now_ms;
        s_control.balance_started_ms = now_ms;
        s_control.balance_elapsed_ms = 0u;
        if (!s_control.startup_ir_scan_active) {
            s_control.balance_cycle_had_pulse = true;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = s_control.startup_ir_scan_active
            ? BLC_CONTROL_BALANCE_IR_WAIT_SAMPLE
            : BLC_CONTROL_BALANCE_RUN;
        LOGI("BLC", "%s start cell=%u\r\n",
             s_control.startup_ir_scan_active ? "startup IR DCDC" :
                                                 "balance PWM",
             (unsigned)(s_control.target_index + 1u));
        break;

    case BLC_CONTROL_BALANCE_RUN:
        {
            DCDC_PowerStatus_t dcdc_status;
            if (!DCDC_PowerGetStatus(&dcdc_status)) {
                enter_fault();
                break;
            }
            s_control.balance_elapsed_ms = now_ms -
                                           s_control.balance_started_ms;
            if (dcdc_status.state == DCDC_STATE_FAULT) {
                const bool recoverable_protection =
                    !dcdc_status.protection_lockout &&
                    (dcdc_status.fault == DCDC_FAULT_OVERVOLTAGE ||
                     dcdc_status.fault == DCDC_FAULT_OVERCURRENT);
                if (!recoverable_protection) {
                    BLC_V4_MarkInvalid(BLC_V4_FLAG_DCDC_FAULT);
                    enter_fault();
                } else {
                    BLC_V4_MarkInvalid(BLC_V4_FLAG_OVP_OCP);
                    s_control.balance_stop_requested = true;
                    s_control.state = BLC_CONTROL_BALANCE_POWER_STOP;
                }
                break;
            }
            if (dcdc_status.state == DCDC_STATE_PROTECTION_RECOVERY) {
                s_control.balance_stop_requested = true;
                s_control.state = BLC_CONTROL_BALANCE_POWER_STOP;
                break;
            }
            if (s_control.balance_stop_requested ||
                s_control.balance_elapsed_ms >= s_control.balance_time_ms) {
                s_control.state = BLC_CONTROL_BALANCE_POWER_STOP;
            }
        }
        break;

    case BLC_CONTROL_BALANCE_POWER_STOP:
        HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
        if (!DCDC_PowerRequestStop()) {
            enter_fault();
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_WAIT_POWER_OFF;
        break;

    case BLC_CONTROL_BALANCE_WAIT_POWER_OFF:
        if (!DCDC_PowerIsSafeToMeasure()) {
            if (elapsed(now_ms, s_control.state_started_ms,
                        DCDC_STOP_TIMEOUT_MS)) {
                enter_fault();
            }
            break;
        }
        BLC_V4_PulseStop();
        /* Keep the selected balancing route active while DCDC is off.  The
         * IR pulse reuses this route; tearing it down here leaves PB1/VRC
         * disconnected even though the DCDC current feedback can still show
         * a residual current. */
        s_control.ir_route_held = true;
        s_control.balance_relax_started_ms = now_ms;
        s_control.ir_measurement_started = false;
        s_control.ir_measurement_done = false;
        s_control.state = BLC_CONTROL_BALANCE_RELAX;
        s_control.state_started_ms = now_ms;
        break;

    case BLC_CONTROL_BALANCE_ROUTE_STOP:
        {
            const BLC_Result_t result = BLC_Service_Stop();
            if (result == BLC_BUSY) {
                break;
            }
            if (result != BLC_OK) {
                s_control.route_error_count++;
                enter_fault();
                break;
            }
        }
        if (s_control.route_stop_for_startup_ir) {
            const bool ir_valid = startup_ir_scan_valid();
            s_control.route_stop_for_startup_ir = false;
            s_control.ir_route_held = false;
            if ((s_control.target_index + 1U) < BLC_CONTROL_CELL_COUNT) {
                ++s_control.target_index;
                s_control.ir_measurement_started = false;
                s_control.ir_measurement_done = false;
                s_control.state_started_ms = now_ms;
                s_control.state = BLC_CONTROL_BALANCE_ROUTE_START;
                LOGI("BLCIR", "startup IR next cell=%u\r\n",
                     (unsigned)(s_control.target_index + 1U));
            } else {
                s_control.startup_ir_scan_active = false;
                s_control.balance_active = false;
                s_control.state = BLC_CONTROL_MEAS_IDLE;
                if (s_control.ir_scan_is_post_balance) {
                    if (ir_valid) {
                        BLC_Ir_CommitScan();
                    }
                    s_control.ir_scan_is_post_balance = false;
                    s_control.ir_measurement_started = false;
                    s_control.ir_measurement_done = false;
                    LOGI("BLCIR", "post-balance IR scan complete valid=%u\r\n",
                         ir_valid ? 1U : 0U);
                    schedule_next_auto_scan(now_ms);
                } else if (ir_valid) {
                    BLC_Ir_CommitScan();
                    s_control.startup_ir_pending = false;
                    LOGI("BLCIR", "startup IR scan complete valid=1\r\n");
                    if (BLC_OPERATION_MODE == BLC_OPERATION_MODE_AUTO &&
                        balance_start_conditions_ready()) {
                        if (!BLC_Control_RequestBalanceStart(0u)) {
                            schedule_next_auto_scan(now_ms);
                        }
                    } else {
                        schedule_next_auto_scan(now_ms);
                    }
                } else {
                    LOGW("BLCIR", "startup IR scan incomplete; retry after Vcell scan\r\n");
                    s_control.startup_ir_pending = true;
                    schedule_next_auto_scan(now_ms);
                }
            }
        } else if (s_control.route_stop_for_scan) {
            s_control.route_stop_for_scan = false;
            s_control.ir_route_held = false;
            request_ntc_full_scan();
            s_control.cell_valid_mask = 0u;
            s_control.scan_active = true;
            s_control.measurement_channel = 1u;
            s_control.pending_measurement_channel = 0u;
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_MEAS_SELECT;
            LOGI("BLC", "balance relax complete; rescan start\r\n");
        } else if (s_control.route_stop_for_complete) {
            s_control.route_stop_for_complete = false;
            s_control.ir_route_held = false;
            s_control.balance_active = false;
            s_control.state = BLC_CONTROL_BALANCE_COMPLETE;
        } else if (s_control.route_stop_for_suspend) {
            /* OTA/Suspend requested while route was active.
             * Hardware relay is already open (ROUTE_STOP called BLC_Service_Stop).
             * Return to MEAS_IDLE so the OTA state machine can proceed. */
            s_control.route_stop_for_suspend = false;
            s_control.ir_route_held = false;
            s_control.balance_active = false;
            s_control.scan_active = false;
            s_control.startup_ir_scan_active = false;
            s_control.state = BLC_CONTROL_MEAS_IDLE;
            LOGI("BLC", "route stop for suspend; returning to IDLE\r\n");
        } else {
            s_control.state_started_ms = now_ms;
            s_control.balance_relax_started_ms = now_ms;
            s_control.ir_measurement_started = false;
            s_control.ir_measurement_done = false;
            s_control.state = BLC_CONTROL_BALANCE_RELAX;
        }
        break;

    case BLC_CONTROL_BALANCE_RELAX:
        if (s_control.ir_route_held) {
            if (service_faulted() ||
                BLC_GetOwner(route) != BLC_OWNER_BALANCING ||
                (BLC_GetLogicalOutput(route) & BLC_BIT_EN) == 0u) {
                enter_fault();
                break;
            }
        } else if (!BLC_IsIdle(route) || BLC_GetOwner(route) != BLC_OWNER_NONE) {
            if (elapsed(now_ms, s_control.state_started_ms,
                        DCDC_STOP_TIMEOUT_MS)) {
                enter_fault();
            }
            break;
        }
        if (s_control.balance_stop_requested) {
            BLC_V4_Abort(BLC_V4_FLAG_ROUTE_FAULT);
            s_control.route_stop_for_complete = true;
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
            break;
        }
        if (!elapsed(now_ms, s_control.balance_relax_started_ms,
                     s_control.balance_relax_time_ms)) {
            break;
        }
        s_control.route_stop_for_scan = true;
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
        break;

    case BLC_CONTROL_BALANCE_IR_ANSW_HIGH:
        if (s_control.balance_stop_requested) {
            HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin,
                              GPIO_PIN_RESET);
            s_control.ir_measurement_done = true;
            s_control.state = BLC_CONTROL_BALANCE_COMPLETE;
            break;
        }
        if (!elapsed(now_ms, s_control.state_started_ms,
                     BLC_IR_ANSW_HIGH_TIME_MS)) {
            break;
        }
        HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_IR_ANSW_POST_DELAY;
        break;

    case BLC_CONTROL_BALANCE_IR_ANSW_POST_DELAY:
        if (s_control.balance_stop_requested) {
            s_control.ir_measurement_done = true;
            s_control.state = BLC_CONTROL_BALANCE_COMPLETE;
            break;
        }
        if (!elapsed(now_ms, s_control.state_started_ms,
                     BLC_IR_POST_ANSW_DELAY_MS)) {
            break;
        }
        if (!prepare_ir_dcdc_config()) {
            BLC_Ir_Invalidate((uint8_t)(s_control.target_index + 1U),
                              BLC_IR_FLAG_CURRENT_INVALID, now_ms,
                              ir_pulse_id());
            s_control.ir_measurement_done = true;
            enter_fault();
            break;
        }
        if (!DCDC_PowerRequestStart()) {
            BLC_Ir_Invalidate((uint8_t)(s_control.target_index + 1U),
                              BLC_IR_FLAG_CURRENT_INVALID, now_ms,
                              ir_pulse_id());
            s_control.ir_measurement_done = true;
            LOGW("BLCIR", "relax pulse rejected cell=%u\r\n",
                 (unsigned)(s_control.target_index + 1U));
            s_control.state = BLC_CONTROL_BALANCE_RELAX;
            break;
        }
        s_control.ir_pulse_started_ms = now_ms;
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_IR_WAIT_SAMPLE;
        LOGI("BLCIR", "relax DCDC CV-CC start cell=%u\r\n",
             (unsigned)(s_control.target_index + 1U));
        break;

    case BLC_CONTROL_BALANCE_IR_WAIT_SAMPLE:
        {
            DCDC_PowerStatus_t dcdc_status;
            if (!DCDC_PowerGetStatus(&dcdc_status)) {
                enter_fault();
                break;
            }
            if (dcdc_status.state == DCDC_STATE_FAULT) {
                const bool recoverable_protection =
                    !dcdc_status.protection_lockout &&
                    (dcdc_status.fault == DCDC_FAULT_OVERVOLTAGE ||
                     dcdc_status.fault == DCDC_FAULT_OVERCURRENT);
                if (!recoverable_protection) {
                    BLC_Ir_Invalidate((uint8_t)(s_control.target_index + 1U),
                                      BLC_IR_FLAG_CURRENT_INVALID, now_ms,
                                      ir_pulse_id());
                    enter_fault();
                } else {
                    BLC_Ir_Invalidate((uint8_t)(s_control.target_index + 1U),
                                      BLC_IR_FLAG_CURRENT_INVALID, now_ms,
                                      ir_pulse_id());
                    s_control.state = BLC_CONTROL_BALANCE_IR_POWER_STOP;
                }
                break;
            }
            if (dcdc_status.state == DCDC_STATE_PROTECTION_RECOVERY) {
                BLC_Ir_Invalidate((uint8_t)(s_control.target_index + 1U),
                                  BLC_IR_FLAG_CURRENT_INVALID, now_ms,
                                  ir_pulse_id());
                s_control.state = BLC_CONTROL_BALANCE_IR_POWER_STOP;
                break;
            }
            if (!elapsed(now_ms, s_control.ir_pulse_started_ms,
                         BLC_IR_SAMPLE_DELAY_MS)) {
                break;
            }
            (void)ir_capture_loaded();
            ir_evaluate_and_log(now_ms);
            if (!DCDC_PowerRequestStop()) {
                enter_fault();
                break;
            }
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_BALANCE_IR_WAIT_POWER_OFF;
        }
        break;

    case BLC_CONTROL_BALANCE_IR_POWER_STOP:
        HAL_GPIO_WritePin(ANSW_IO_GPIO_Port, ANSW_IO_Pin, GPIO_PIN_RESET);
        if (!DCDC_PowerRequestStop()) {
            enter_fault();
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_IR_WAIT_POWER_OFF;
        break;

    case BLC_CONTROL_BALANCE_IR_WAIT_POWER_OFF:
        if (!DCDC_PowerIsSafeToMeasure()) {
            if (elapsed(now_ms, s_control.state_started_ms,
                        DCDC_STOP_TIMEOUT_MS)) {
                enter_fault();
            }
            break;
        }
        if (!restore_ir_dcdc_config()) {
            enter_fault();
            break;
        }
        s_control.ir_measurement_done = true;
        if (s_control.startup_ir_scan_active || s_control.balance_stop_requested) {
            /* Also enter ROUTE_STOP when Suspend has interrupted a startup IR scan
             * (startup_ir_scan_active was cleared by Suspend but route is still held). */
            BLC_V4_PulseStop();
            s_control.route_stop_for_startup_ir = s_control.startup_ir_scan_active;
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_STOP;
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_BALANCE_RELAX;
        break;

    case BLC_CONTROL_BALANCE_RECOVERY:
        {
            const uint32_t cooldown_ms = s_control.recovery_cycle_cooldown
                ? BLC_BALANCE_CYCLE_COOLDOWN_MS
                : BLC_BALANCE_RECOVERY_COOLDOWN_MS;
            if (!elapsed(now_ms, s_control.recovery_started_ms,
                         cooldown_ms)) {
                break;
            }
            LOGI("BLC", "recovery wait complete cooldown=%lums\r\n",
                 (unsigned long)cooldown_ms);
            if (!DCDC_PowerRecoverToIdle()) {
                break;
            }
            if (BLC_Service_RecoverSafeState() != BLC_OK) {
                LOGW("BLC", "recovery route reinit failed\r\n");
                break;
            }
            s_control.balance_active = false;
            s_control.balance_stop_requested = false;
            s_control.cell_valid_mask = 0u;
            s_control.scan_active = false;
            s_control.measurement_channel = 0u;
            s_control.pending_measurement_channel = 0u;
            s_control.recovery_scan_pending = true;
            request_ntc_full_scan();
            s_control.resume_after_scan =
                !s_control.recovery_cycle_cooldown ||
                (BLC_OPERATION_MODE == BLC_OPERATION_MODE_AUTO);
            s_control.auto_scan_pending = s_control.resume_after_scan;
            s_control.state = BLC_CONTROL_MEAS_IDLE;
            if (!BLC_Control_RequestScan()) {
                s_control.recovery_scan_pending = false;
                s_control.resume_after_scan = false;
                s_control.auto_scan_pending = false;
                schedule_next_auto_scan(now_ms);
                LOGW("BLC", "recovery scan request rejected\r\n");
            } else {
                LOGI("BLC", "recovery scan start retry=%u\r\n",
                     (unsigned)s_control.recovery_retry_count);
            }
        }
        break;

    case BLC_CONTROL_BALANCE_COMPLETE:
        s_control.balance_active = false;
        s_control.balance_stop_requested = false;
        s_control.balance_elapsed_ms = 0u;
        if (s_control.balance_cycle_had_pulse) {
            s_control.balance_cycle_had_pulse = false;
            s_control.ir_scan_is_post_balance = true;
            s_control.startup_ir_scan_active = true;
            s_control.target_index = 0U;
            s_control.ir_measurement_started = false;
            s_control.ir_measurement_done = false;
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_BALANCE_ROUTE_START;
            LOGI("BLCIR", "post-balance IR scan start cell=1\r\n");
            break;
        }
        s_control.state = BLC_CONTROL_MEAS_IDLE;
        schedule_next_auto_scan(now_ms);
        LOGI("BLC", "balance complete delta_mv=%u scans=%lu\r\n",
             (unsigned)g_bms.cell_voltage_diff_mv,
             (unsigned long)s_control.scan_count);
        break;

    case BLC_CONTROL_FAULT:
        /* Hardware relay is already safe (HC595 nOE pulled HIGH by enter_fault).
         * Wait a short cooldown then return to IDLE so that OTA or any
         * other recovery path (e.g. Suspend → NVIC_SystemReset) can proceed.
         * Without this case the switch would fall through to default and call
         * enter_fault() again, creating an infinite loop that blocks OTA. */
        if (elapsed(now_ms, s_control.state_started_ms, 3000U)) {
            s_control.state = BLC_CONTROL_MEAS_IDLE;
            LOGW("BLC", "fault recovered to IDLE\r\n");
        }
        break;

    default:
        enter_fault();
        break;
    }
    BLC_Ntc_Process(now_ms, s_control.state != BLC_CONTROL_BALANCE_ANSW_POST_DELAY &&
                    s_control.state != BLC_CONTROL_BALANCE_IR_WAIT_SAMPLE);
    process_relay_cell_temperature();
}

void BLC_Control_Suspend(void)
{
    /* Force completely stop all background auto logic */
    s_control.measurement_stop_requested = true;
    s_control.balance_stop_requested = true;
    
    /* Disable auto modes */
    s_control.scan_auto = false;
    s_control.measurement_auto = false;
    s_control.auto_scan_pending = false;
    s_control.resume_after_scan = false;
    s_control.startup_ir_pending = false;
    s_control.startup_ir_scan_active = false;
    s_control.recovery_scan_pending = false;
    s_control.ntc_scan_pending = false;
    
    /* If a balance/IR route is currently active, signal ROUTE_STOP to
     * return directly to MEAS_IDLE rather than looping back to RELAX.
     * This prevents a deadlock when OTA is triggered mid-scan. */
    s_control.route_stop_for_suspend = true;
    
    /* Push auto next scan far into future to prevent trigger */
    s_control.auto_next_scan_ms = UINT32_MAX;
}

const BLC_Control_t *BLC_Control_GetState(void)
{
    return &s_control;
}
