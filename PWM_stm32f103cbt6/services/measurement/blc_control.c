#include "blc_control.h"

#include "adc.h"
#include "blc_service.h"
#include "logger.h"
#include "main.h"

static BLC_Control_t s_control;

static bool elapsed(uint32_t now_ms, uint32_t start_ms, uint32_t delay_ms)
{
    return (uint32_t)(now_ms - start_ms) >= delay_ms;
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
    s_control.measurement_stop_requested = false;
    s_control.min_raw = 0u;
    s_control.max_raw = 0u;
    s_control.delta_raw = 0u;
    s_control.target_raw = 0u;
    s_control.adc_error_count = 0u;

    for (uint8_t i = 0u; i < BLC_CONTROL_CELL_COUNT; i++) {
        s_control.cell_raw[i] = 0u;
    }
}

bool BLC_Control_RequestMeasurementCell(uint8_t channel)
{
    if ((channel < 1u) || (channel > BLC_CONTROL_CELL_COUNT)) {
        return false;
    }

    if (s_control.state != BLC_CONTROL_MEAS_IDLE ||
        BLC_GetOwner(BLC_Service_GetHandle()) != BLC_OWNER_NONE ||
        !BLC_IsIdle(BLC_Service_GetHandle())) {
        return false;
    }

    s_control.measurement_channel = channel;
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

    if (s_control.state == BLC_CONTROL_MEAS_IDLE) {
        return true;
    }

    /* The active timed sequence is never aborted from UART.  The request is
     * latched and the route is cleared at the next safe boundary. */
    s_control.measurement_stop_requested = true;
    return true;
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
        /* No automatic scan and no automatic StartCell.  UART owns the
         * transition out of this state. */
        break;

    case BLC_CONTROL_MEAS_SELECT:
        if (s_control.measurement_stop_requested) {
            s_control.measurement_channel = 0u;
            s_control.measurement_stop_requested = false;
            s_control.state = BLC_CONTROL_MEAS_IDLE;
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
        s_control.state = BLC_CONTROL_MEAS_SAMPLE;
        break;

    case BLC_CONTROL_MEAS_SAMPLE:
        {
            const ADC_CellScanStatus_t adc_status =
                ADC_CellScanProcess(&sample);
            if (adc_status == ADC_CELL_CONVERTING) {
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
                s_control.cell_raw[index] = sample;
                g_bms.adc_cell_voltage[index] = sample;
                LOGI("BLC", "sample channel=%u raw=%u route=0x%04x\r\n",
                     (unsigned)s_control.measurement_channel,
                     (unsigned)sample,
                     (unsigned)BLC_GetLogicalOutput(route));
            }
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
            LOGI("BLC", "measurement route cleared channel=%u\r\n",
                 (unsigned)s_control.measurement_channel);
            s_control.measurement_channel = 0u;
            s_control.measurement_stop_requested = false;
            s_control.state = BLC_CONTROL_MEAS_IDLE;
            s_control.state_started_ms = now_ms;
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
