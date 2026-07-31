#include "blc_control.h"

#include "adc.h"
#include "blc_service.h"
#include "logger.h"

static BLC_Control_t s_control;

static bool elapsed(uint32_t now_ms, uint32_t start_ms, uint32_t delay_ms)
{
    return (uint32_t)(now_ms - start_ms) >= delay_ms;
}

static void enter_fault(void)
{
    if (s_control.state == BLC_CONTROL_FAULT) {
        return;
    }
    BLC_Service_ForceSafeState();
    s_control.state = BLC_CONTROL_FAULT;
    LOGE("BLC", "control fault adc_errors=%lu state=%u\r\n",
         (unsigned long)s_control.adc_error_count,
         (unsigned)s_control.state);
}

void BLC_Control_Init(void)
{
#if BLC_ROUTE_TEST_ENABLED
    s_control.state = BLC_CONTROL_ROUTE_TEST_START;
#else
    s_control.state = BLC_CONTROL_SCAN_SELECT;
#endif
    s_control.state_started_ms = HAL_GetTick();
    s_control.balance_started_ms = 0u;
    s_control.scan_index = 0u;
    s_control.target_index = 0u;
    s_control.max_index = 0u;
    s_control.route_test_target_cell = 1u;
    s_control.pending_route_test_cell = 0u;
    s_control.min_raw = 0u;
    s_control.max_raw = 0u;
    s_control.delta_raw = 0u;
    s_control.target_raw = 0u;
    s_control.adc_error_count = 0u;
    for (uint8_t i = 0u; i < BLC_CONTROL_CELL_COUNT; i++) {
        s_control.cell_raw[i] = 0u;
    }
}

bool BLC_Control_RequestRouteTestCell(uint8_t target_cell)
{
    if ((target_cell < 1u) || (target_cell > 8u)) {
        return false;
    }

    if ((s_control.state == BLC_CONTROL_ROUTE_TEST_START) ||
        (s_control.state == BLC_CONTROL_ROUTE_TEST_WAIT_IDLE)) {
        s_control.route_test_target_cell = target_cell;
        s_control.pending_route_test_cell = 0u;
    } else {
        /* Do not alter a route already being driven. Apply on next idle. */
        s_control.pending_route_test_cell = target_cell;
    }
    return true;
}

void BLC_Control_Process(uint32_t now_ms)
{
    uint16_t sample;

#if BLC_ROUTE_TEST_ENABLED
    switch (s_control.state) {
    case BLC_CONTROL_ROUTE_TEST_START:
        if (s_control.pending_route_test_cell != 0u) {
            s_control.route_test_target_cell = s_control.pending_route_test_cell;
            s_control.pending_route_test_cell = 0u;
        }
        if (BLC_IsIdle(BLC_Service_GetHandle()) &&
            elapsed(now_ms, s_control.state_started_ms,
                    BLC_ROUTE_TEST_OFF_TIME_MS)) {
            const BLC_Result_t result =
                BLC_Service_StartCell(s_control.route_test_target_cell);
            if (result == BLC_BUSY) {
                /* SPI/DMA may still be completing the final teardown frame.
                 * Retry on the next main-loop pass without entering FAULT. */
                return;
            }
            if (result != BLC_OK) {
                enter_fault();
                break;
            }
            const BLC_HandleTypeDef *route = BLC_Service_GetHandle();
            LOGI("BLC", "route test start Cell%u logical=0x%04x\r\n",
                 (unsigned)s_control.route_test_target_cell,
                 (unsigned)BLC_GetLogicalOutput(route));
            s_control.state = BLC_CONTROL_ROUTE_TEST_WAIT_READY;
            s_control.state_started_ms = now_ms;
        }
        return;

    case BLC_CONTROL_ROUTE_TEST_WAIT_READY:
        if (BLC_GetFaultReason(BLC_Service_GetHandle()) != BLC_FAULT_NONE) {
            enter_fault();
        } else if (BLC_IsBalancing(BLC_Service_GetHandle())) {
            s_control.state = BLC_CONTROL_ROUTE_TEST_RUN;
            s_control.state_started_ms = now_ms;
            LOGI("BLC", "route test Cell%u EN/PWM active\r\n",
                 (unsigned)s_control.route_test_target_cell);
        } else if (elapsed(now_ms, s_control.state_started_ms,
                           BLC_BALANCE_TIMEOUT_MS)) {
            enter_fault();
        }
        return;

    case BLC_CONTROL_ROUTE_TEST_RUN:
        if (elapsed(now_ms, s_control.state_started_ms,
                    BLC_ROUTE_TEST_ON_TIME_MS)) {
            if (BLC_Service_Stop() != BLC_OK) {
                enter_fault();
                break;
            }
            LOGI("BLC", "route test stop Cell%u\r\n",
                 (unsigned)s_control.route_test_target_cell);
            s_control.state = BLC_CONTROL_ROUTE_TEST_WAIT_IDLE;
            s_control.state_started_ms = now_ms;
        }
        return;

    case BLC_CONTROL_ROUTE_TEST_WAIT_IDLE:
        if (BLC_GetFaultReason(BLC_Service_GetHandle()) != BLC_FAULT_NONE) {
            LOGE("BLC", "route test teardown fault route_state=%u\r\n",
                 (unsigned)BLC_GetState(BLC_Service_GetHandle()));
            enter_fault();
            return;
        }
        if (BLC_IsIdle(BLC_Service_GetHandle())) {
            s_control.state = BLC_CONTROL_ROUTE_TEST_START;
            s_control.state_started_ms = now_ms;
        }
        return;

    default:
        break;
    }
#endif

    switch (s_control.state) {
    case BLC_CONTROL_SCAN_SELECT:
        if (!BLC_IsIdle(BLC_Service_GetHandle())) {
            break;
        }
        if (BLC_Service_SelectCellForMeasurement((uint8_t)(s_control.scan_index + 1u)) != BLC_OK) {
            enter_fault();
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_SCAN_WAIT_ROUTE;
        break;

    case BLC_CONTROL_SCAN_WAIT_ROUTE:
        if (BLC_IsMeasurementRouteReady(BLC_Service_GetHandle())) {
            s_control.state_started_ms = now_ms;
            s_control.state = BLC_CONTROL_SCAN_SETTLE;
        }
        break;

    case BLC_CONTROL_SCAN_SETTLE:
        if (elapsed(now_ms, s_control.state_started_ms, BLC_ADC_SETTLE_MS)) {
            s_control.state = BLC_CONTROL_SCAN_ADC_START;
        }
        break;

    case BLC_CONTROL_SCAN_ADC_START:
        if (BLC_GetOwner(BLC_Service_GetHandle()) != BLC_OWNER_MEASUREMENT ||
            !BLC_IsMeasurementRouteReady(BLC_Service_GetHandle())) {
            break;
        }
        if (!ADC_CellScanStart()) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        s_control.state = BLC_CONTROL_SCAN_SAMPLE;
        break;

    case BLC_CONTROL_SCAN_SAMPLE:
        {
        const ADC_CellScanStatus_t adc_status = ADC_CellScanProcess(&sample);
        if (adc_status == ADC_CELL_CONVERTING) {
            break;
        }
        if (adc_status == ADC_CELL_ERROR || adc_status != ADC_CELL_COMPLETE) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        if (BLC_GetOwner(BLC_Service_GetHandle()) != BLC_OWNER_MEASUREMENT) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        LOGI("BLC", "sample cell=%u raw=%u route=0x%04x\r\n",
             (unsigned)(s_control.scan_index + 1u),
             (unsigned)sample,
             (unsigned)BLC_GetLogicalOutput(BLC_Service_GetHandle()));
        if ((sample < BLC_CELL_ADC_RAW_MIN) ||
            (sample > BLC_CELL_ADC_RAW_MAX)) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        s_control.cell_raw[s_control.scan_index] = sample;
        g_bms.adc_cell_voltage[s_control.scan_index] = sample;
        if (BLC_Service_ClearMeasurementRoute() != BLC_OK) {
            enter_fault();
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_SCAN_NEXT;
        break;
        }

    case BLC_CONTROL_SCAN_NEXT:
        if (!BLC_IsIdle(BLC_Service_GetHandle())) {
            break;
        }
        s_control.state_started_ms = now_ms;
        s_control.state = BLC_CONTROL_SCAN_WAIT_INTER_ROUTE;
        break;

    case BLC_CONTROL_SCAN_WAIT_INTER_ROUTE:
        if (!elapsed(now_ms, s_control.state_started_ms,
                    BLC_INTER_ROUTE_DEADTIME_MS)) {
            break;
        }
        s_control.scan_index++;
        if (s_control.scan_index < BLC_CONTROL_CELL_COUNT) {
            s_control.state = BLC_CONTROL_SCAN_SELECT;
        } else {
            s_control.state = BLC_CONTROL_SCAN_EVALUATE;
        }
        break;

    case BLC_CONTROL_SCAN_EVALUATE:
        if (!BLC_Control_EvaluateRaw(s_control.cell_raw,
                                     &s_control.min_raw,
                                     &s_control.max_raw,
                                     &s_control.delta_raw,
                                     &s_control.target_index,
                                     &s_control.max_index)) {
            enter_fault();
            break;
        }
        s_control.target_raw = (uint16_t)(s_control.min_raw +
                                          (s_control.delta_raw / 2u));
        LOGI("BLC", "scan min=%u max=%u delta=%u target=cell%u\r\n",
             (unsigned)s_control.min_raw,
             (unsigned)s_control.max_raw,
             (unsigned)s_control.delta_raw,
             (unsigned)(s_control.target_index + 1u));
        if (s_control.max_raw <= BLC_EMPTY_PACK_MAX_RAW) {
            LOGI("BLC", "empty-pack bring-up max_raw=%u, no balancing\r\n",
                 (unsigned)s_control.max_raw);
            s_control.scan_index = 0u;
            s_control.state = BLC_CONTROL_SCAN_SELECT;
        } else if (s_control.delta_raw <= BLC_DELTA_THRESHOLD_RAW) {
            s_control.scan_index = 0u;
            s_control.state = BLC_CONTROL_SCAN_SELECT;
        } else {
            if (BLC_Service_StartCell((uint8_t)(s_control.target_index + 1u)) != BLC_OK) {
                enter_fault();
                break;
            }
            s_control.balance_started_ms = now_ms;
            s_control.state = BLC_CONTROL_BALANCE_WAIT_READY;
        }
        break;

    case BLC_CONTROL_BALANCE_WAIT_READY:
        if (BLC_GetFaultReason(BLC_Service_GetHandle()) != BLC_FAULT_NONE) {
            enter_fault();
        } else if (BLC_IsBalancing(BLC_Service_GetHandle())) {
            s_control.state = BLC_CONTROL_BALANCING;
        } else if (elapsed(now_ms, s_control.balance_started_ms,
                           BLC_BALANCE_TIMEOUT_MS)) {
            enter_fault();
        }
        break;

    case BLC_CONTROL_BALANCING:
        if (elapsed(now_ms, s_control.balance_started_ms,
                    BLC_BALANCE_TIMEOUT_MS)) {
            enter_fault();
            break;
        }
        if (!adc_read_selected_cell_raw(&sample)) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        if ((sample < BLC_CELL_ADC_RAW_MIN) ||
            (sample > BLC_CELL_ADC_RAW_MAX)) {
            s_control.adc_error_count++;
            enter_fault();
            break;
        }
        g_bms.adc_cell_voltage[s_control.target_index] = sample;
        if (sample >= s_control.target_raw) {
            s_control.state = BLC_CONTROL_BALANCE_STOP;
        }
        break;

    case BLC_CONTROL_BALANCE_STOP:
        if (BLC_Service_Stop() != BLC_OK) {
            enter_fault();
            break;
        }
        s_control.scan_index = 0u;
        s_control.state = BLC_CONTROL_SCAN_SELECT;
        break;

    case BLC_CONTROL_FAULT:
    default:
        BLC_Service_ForceSafeState();
        break;
    }
}

const BLC_Control_t *BLC_Control_GetState(void)
{
    return &s_control;
}
