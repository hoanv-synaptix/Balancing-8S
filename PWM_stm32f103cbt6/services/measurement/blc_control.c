#include "blc_control.h"

#include "adc.h"
#include "blc_service.h"
#include "logger.h"
#include "main.h"
#include "dcdc_power.h"

static BLC_Control_t s_control;
static void enter_fault(void);

static uint16_t adc_raw_to_cell_mv(uint16_t raw)
{
    /* adc_get_vdd_uv() is derived at boot from the internal 1.2 V VREFINT.
     * It is the actual VDDA/full-scale reference of the STM32 ADC. */
    const uint64_t vdda_uv = adc_get_vdd_uv();
    const uint64_t numerator = (uint64_t)raw * vdda_uv *
                               BLC_CELL_SENSE_GAIN_DEN;
    const uint64_t denominator = (uint64_t)BLC_ADC_MAX_COUNT *
                                 BLC_CELL_SENSE_GAIN_NUM * 1000u;
    uint64_t voltage_mv = (numerator + (denominator / 2u)) / denominator;

    if (voltage_mv > UINT16_MAX) {
        voltage_mv = UINT16_MAX;
    }
    return (uint16_t)voltage_mv;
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

static void enter_fault(void)
{
    if (s_control.state == BLC_CONTROL_FAULT) {
        return;
    }

    BLC_Service_ForceSafeState();
    s_control.state = BLC_CONTROL_FAULT;
    s_control.measurement_stop_requested = false;
    s_control.waiting_power_safe = false;
    LOGE("BLC", "control fault adc_errors=%lu state=%u\r\n",
         (unsigned long)s_control.adc_error_count,
         (unsigned)s_control.state);
}

void BLC_Control_Init(void)
{
    s_control.state = BLC_CONTROL_MEAS_IDLE;
    s_control.state_started_ms = HAL_GetTick();
    s_control.balance_started_ms = 0u;
    s_control.scan_index = 0u;
    s_control.target_index = 0u;
    s_control.max_index = 0u;
    s_control.measurement_channel = 0u;
    s_control.pending_measurement_channel = 0u;
    s_control.adc_next_sample_ms = 0u;
    s_control.measurement_stop_requested = false;
    s_control.min_raw = 0u;
    s_control.max_raw = 0u;
    s_control.delta_raw = 0u;
    s_control.target_raw = 0u;
    s_control.adc_error_count = 0u;

    for (uint8_t i = 0u; i < BLC_CONTROL_CELL_COUNT; i++) {
        s_control.cell_raw[i] = 0u;
        s_control.cell_voltage_mv[i] = 0u;
    }
}

bool BLC_Control_RequestMeasurementCell(uint8_t channel)
{
    const BLC_HandleTypeDef *route = BLC_Service_GetHandle();

    if ((channel < 1u) || (channel > BLC_CONTROL_CELL_COUNT)) {
        return false;
    }

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL) {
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

bool BLC_Control_RequestMeasurementStop(void)
{
    if (s_control.state == BLC_CONTROL_FAULT) {
        return false;
    }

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

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL) {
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

    if (s_control.state == BLC_CONTROL_FAULT || route == NULL) {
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

    if (s_control.state == BLC_CONTROL_FAULT) {
        return;
    }

    switch (s_control.state) {
    case BLC_CONTROL_MEAS_IDLE:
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
        } else {
            s_control.state = BLC_CONTROL_MEAS_SETTLE;
            s_control.state_started_ms = now_ms;
        }
        break;

    case BLC_CONTROL_MEAS_SETTLE:
        if (s_control.measurement_stop_requested) {
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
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
        s_control.state = BLC_CONTROL_MEAS_SAMPLE;
        break;

    case BLC_CONTROL_MEAS_SAMPLE:
        if (s_control.measurement_stop_requested) {
            ADC_CellScanAbort();
            s_control.state = BLC_CONTROL_MEAS_CLEAR;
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
                const uint16_t voltage_mv = adc_raw_to_cell_mv(sample);
                s_control.cell_raw[index] = sample;
                s_control.cell_voltage_mv[index] = voltage_mv;
                g_bms.adc_cell_voltage[index] = sample;
                g_bms.cell_voltage_mv[index] = voltage_mv;
                LOGI("BLC", "sample channel=%u raw=%u vdda=%lumV voltage=%umV route=0x%04x\r\n",
                     (unsigned)s_control.measurement_channel,
                     (unsigned)sample,
                     (unsigned long)(adc_get_vdd_uv() / 1000u),
                     (unsigned)voltage_mv,
                     (unsigned)BLC_GetLogicalOutput(route));
                LOGI("BLC", "measurement hold channel=%u; send UART 0 to clear\r\n",
                     (unsigned)s_control.measurement_channel);
            }
            /* Keep the selected route active after the one-shot ADC sample.
             * The route is intentionally cleared only after UART '0'. */
            s_control.state = BLC_CONTROL_MEAS_HOLD;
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
            }
        }
        break;

    default:
        enter_fault();
        break;
    }
}

const BLC_Control_t *BLC_Control_GetState(void)
{
    return &s_control;
}
