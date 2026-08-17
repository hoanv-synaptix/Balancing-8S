#include "blc_route.h"
#include "logger.h"

extern TIM_HandleTypeDef htim2;
static BLC_HandleTypeDef *s_timed_ctx;

#define BLC_ROUTE_INTERVAL_US       10000u
#define BLC_SPI_TRANSFER_US         8u
#define BLC_SPI_GUARD_US            20u
#define BLC_TIMING_TOLERANCE_US     10u

static void blc_timer_stop(void)
{
    (void)HAL_TIM_OC_Stop_IT(&htim2, TIM_CHANNEL_1);
}

static bool blc_timer_init(void)
{
    TIM_OC_InitTypeDef oc = {0};

    (void)HAL_TIM_OC_Stop_IT(&htim2, TIM_CHANNEL_1);
    htim2.Init.Prescaler = 72u - 1u;
    htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim2.Init.Period = 0xFFFFu;
    htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim2) != HAL_OK ||
        HAL_TIM_OC_Init(&htim2) != HAL_OK) {
        return false;
    }

    oc.OCMode = TIM_OCMODE_TIMING;
    oc.Pulse = 0u;
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    if (HAL_TIM_OC_ConfigChannel(&htim2, &oc, TIM_CHANNEL_1) != HAL_OK) {
        return false;
    }

    __HAL_TIM_SET_COUNTER(&htim2, 0u);
    return HAL_TIM_Base_Start(&htim2) == HAL_OK;
}

static bool blc_timer_arm(uint32_t deadline_us)
{
    (void)HAL_TIM_OC_Stop_IT(&htim2, TIM_CHANNEL_1);
    __HAL_TIM_SET_COMPARE(&htim2, TIM_CHANNEL_1,
                          (uint16_t)deadline_us);
    __HAL_TIM_CLEAR_FLAG(&htim2, TIM_FLAG_CC1);
    return HAL_TIM_OC_Start_IT(&htim2, TIM_CHANNEL_1) == HAL_OK;
}

/* The HC595 latch is the timing reference.  Restarting TIM2 from the DMA
 * completion callback makes the next route frame occur 10 ms after the
 * previous latch edge, instead of 10 ms after DMA was started. */
static void blc_on_hc595_tx_complete(HC595_HandleTypeDef *dev)
{
    const uint32_t now_us = __HAL_TIM_GET_COUNTER(&htim2);

    (void)dev;

    if ((s_timed_ctx != NULL) && s_timed_ctx->timed_sequence_active) {
        if (s_timed_ctx->timed_step_index == 0u) {
            s_timed_ctx->timed_sequence_t0_us = now_us;
            s_timed_ctx->timed_next_latch_us =
                now_us + BLC_ROUTE_INTERVAL_US;
        } else {
            /* TIM2 is a 16-bit free-running counter. Compare deadlines in
             * signed 16-bit modulo arithmetic so a wrap from 0xFFFF to 0 is
             * treated as a few microseconds, not as a large negative error. */
            const int32_t lateness = (int32_t)(int16_t)(
                (uint16_t)now_us -
                (uint16_t)s_timed_ctx->timed_next_latch_us);
            if ((lateness > (int32_t)BLC_TIMING_TOLERANCE_US) ||
                (lateness < -(int32_t)BLC_TIMING_TOLERANCE_US)) {
            s_timed_ctx->fault_reason = BLC_FAULT_DRIVER;
            blc_timer_stop();
            s_timed_ctx->timed_sequence_active = false;
            BLC_HC595_ForceSafe(s_timed_ctx->driver);
            s_timed_ctx->owner = BLC_OWNER_NONE;
            s_timed_ctx->state = BLC_STATE_FAULT;
            LOGE("BLC", "route timing violation step=%u now=%lu expected=%lu\r\n",
                 (unsigned)s_timed_ctx->timed_step_index,
                 (unsigned long)now_us,
                 (unsigned long)s_timed_ctx->timed_next_latch_us);
            return;
            }
        }

        if (s_timed_ctx->timed_step_index + 1u <
            s_timed_ctx->timed_step_count) {
            s_timed_ctx->timed_next_latch_us =
                s_timed_ctx->timed_sequence_t0_us +
                ((uint32_t)(s_timed_ctx->timed_step_index + 1u) *
                 BLC_ROUTE_INTERVAL_US);
            if (!blc_timer_arm(s_timed_ctx->timed_next_latch_us -
                               BLC_SPI_TRANSFER_US - BLC_SPI_GUARD_US)) {
                blc_timer_stop();
                s_timed_ctx->timed_sequence_active = false;
                s_timed_ctx->owner = BLC_OWNER_NONE;
                BLC_HC595_ForceSafe(s_timed_ctx->driver);
                s_timed_ctx->fault_reason = BLC_FAULT_DRIVER;
                s_timed_ctx->state = BLC_STATE_FAULT;
            }
        } else {
            blc_timer_stop();
            s_timed_ctx->timed_sequence_active = false;
            s_timed_ctx->timed_next_latch_us = now_us;
            if (s_timed_ctx->timed_teardown) {
                s_timed_ctx->route.target_cell = 0u;
                s_timed_ctx->measurement_route_active = false;
                s_timed_ctx->measurement_route_ready = false;
                s_timed_ctx->ready_for_pwm = false;
                s_timed_ctx->state = BLC_STATE_COMPLETE;
                s_timed_ctx->owner = BLC_OWNER_NONE;
            } else if (s_timed_ctx->measurement_route_active) {
                s_timed_ctx->measurement_route_ready = true;
                BLC_HC595_SetOutputEnable(s_timed_ctx->driver, true);
                s_timed_ctx->state = BLC_STATE_IDLE;
            } else {
                s_timed_ctx->ready_for_pwm = true;
                BLC_HC595_SetOutputEnable(s_timed_ctx->driver, true);
                s_timed_ctx->state = BLC_STATE_BALANCING;
            }
            s_timed_ctx = NULL;
        }
    }
}

static uint8_t blc_popcount16(uint16_t value)
{
    uint8_t count = 0u;

    while (value != 0u) {
        count += (uint8_t)(value & 1u);
        value >>= 1;
    }

    return count;
}

static bool blc_cell_taps_are_adjacent(uint16_t taps)
{
    for (uint8_t target = 1u; target <= 8u; target++) {
        const uint16_t expected =
            (uint16_t)(BLC_CellTapBit((uint8_t)(target - 1u)) | BLC_CellTapBit(target));
        if (taps == expected) {
            return true;
        }
    }

    return false;
}

static void blc_enter_fault(BLC_HandleTypeDef *ctx, BLC_FaultReason_t reason)
{
    if (ctx == NULL) {
        return;
    }

    if (ctx->state == BLC_STATE_FAULT) {
        return;
    }

    if (ctx->timed_sequence_active) {
        return;
    }

    if (ctx->driver != NULL) {
        BLC_HC595_ForceSafe(ctx->driver);
    }

    ctx->logical_output = BLC_LOGICAL_IDLE;
    ctx->enabled_route_mask = 0u;
    ctx->ready_for_pwm = false;
    ctx->stop_requested = false;
    ctx->pwm_off_confirmed = false;
    ctx->measurement_route_active = false;
    ctx->measurement_route_ready = false;
    ctx->timed_sequence_active = false;
    ctx->timed_teardown = false;
    ctx->fault_reason = reason;
    ctx->state = BLC_STATE_FAULT;
    ctx->owner = BLC_OWNER_NONE;
    LOGE("BLC", "route fault reason=%u logical=0x%04x dma=%u\r\n",
         (unsigned)reason,
         (unsigned)ctx->logical_output,
         (unsigned)ctx->timed_sequence_active);
}

static BLC_Result_t blc_write(BLC_HandleTypeDef *ctx, uint16_t logical_value)
{
    BLC_Result_t valid;

    if ((ctx == NULL) || (ctx->driver == NULL)) {
        return BLC_INVALID_ARGUMENT;
    }

    /* TIM2/DMA is the sole HC595 owner while a timed route is active. */
    if (ctx->timed_sequence_active ||
        HC595_IsBusy(ctx->driver->driver)) {
        return BLC_BUSY;
    }

    valid = BLC_ValidateOutput(ctx, logical_value);
    if (valid != BLC_OK) {
        blc_enter_fault(ctx, ctx->fault_reason);
        return valid;
    }

    if (BLC_HC595_WriteLogical16(ctx->driver, logical_value) != HAL_OK) {
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return BLC_DRIVER_ERROR;
    }

    ctx->logical_output = logical_value;
    if ((logical_value & BLC_BIT_EN) != 0u) {
        ctx->enabled_route_mask = (uint16_t)(logical_value & (uint16_t)~BLC_BIT_EN);
    } else {
        ctx->enabled_route_mask = 0u;
    }

    return BLC_OK;
}

static bool blc_elapsed(uint32_t now_ms, uint32_t start_ms, uint32_t delay_ms)
{
    return ((uint32_t)(now_ms - start_ms) >= delay_ms);
}

static void blc_advance(BLC_HandleTypeDef *ctx, BLC_State_t next, uint32_t now_ms)
{
    ctx->state = next;
    ctx->state_started_ms = now_ms;
}

static BLC_Result_t blc_start_timed_sequence(BLC_HandleTypeDef *ctx,
                                             const uint16_t *values,
                                             uint8_t count,
                                             bool teardown)
{
    if ((ctx == NULL) || (values == NULL) ||
        (count == 0u) || (count > BLC_MAX_TIMED_STEPS)) {
        return BLC_INVALID_ARGUMENT;
    }
    if (HC595_IsBusy(ctx->driver->driver) || ctx->timed_sequence_active) {
        return BLC_BUSY;
    }

    for (uint8_t i = 0u; i < count; i++) {
        ctx->timed_step_values[i] = values[i];
    }
    ctx->timed_step_count = count;
    ctx->timed_step_index = 0u;
    ctx->timed_teardown = teardown;
    ctx->timed_sequence_active = true;
    s_timed_ctx = ctx;
    ctx->driver->driver->tx_complete_callback = blc_on_hc595_tx_complete;
    blc_timer_stop();

    if (BLC_HC595_StartWriteLogical16Async(ctx->driver,
                                           ctx->timed_step_values[0]) != HAL_OK) {
        ctx->timed_sequence_active = false;
        s_timed_ctx = NULL;
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return BLC_DRIVER_ERROR;
    }
    ctx->logical_output = ctx->timed_step_values[0];
    ctx->enabled_route_mask = 0u;
    return BLC_OK;
}

void BLC_TimerEvent(void)
{
    BLC_HandleTypeDef *ctx = s_timed_ctx;

    if ((ctx == NULL) || !ctx->timed_sequence_active) {
        blc_timer_stop();
        return;
    }
    if (ctx->driver->driver->last_hal_status != HAL_OK) {
        blc_timer_stop();
        ctx->timed_sequence_active = false;
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return;
    }
    if (HC595_IsBusy(ctx->driver->driver)) {
        blc_timer_stop();
        ctx->timed_sequence_active = false;
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return;
    }

    if (ctx->timed_step_index + 1u >= ctx->timed_step_count) {
        blc_timer_stop();
        ctx->timed_sequence_active = false;
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return;
    }

    ctx->timed_step_index++;

    if (BLC_HC595_StartWriteLogical16Async(
            ctx->driver, ctx->timed_step_values[ctx->timed_step_index]) != HAL_OK) {
        blc_timer_stop();
        ctx->timed_sequence_active = false;
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
    } else {
        ctx->logical_output = ctx->timed_step_values[ctx->timed_step_index];
        ctx->enabled_route_mask =
            ((ctx->logical_output & BLC_BIT_EN) != 0u)
                ? (uint16_t)(ctx->logical_output & (uint16_t)~BLC_BIT_EN)
                : 0u;
    }
}

void HAL_TIM_OC_DelayElapsedCallback(TIM_HandleTypeDef *htim)
{
    if ((htim != NULL) && (htim->Instance == TIM2)) {
        BLC_TimerEvent();
    }
}

BLC_Result_t BLC_BuildRoute(uint8_t target_cell, BLC_Route_t *route)
{
    if (route == NULL) {
        return BLC_INVALID_ARGUMENT;
    }

    if ((target_cell < 1u) || (target_cell > 8u)) {
        return BLC_INVALID_CELL;
    }

    /* The public channel number is 1-based.  A channel selects two adjacent
     * taps, and both selectors use the parity of that channel number. */
    const bool even_channel = ((target_cell % 2u) == 0u);

    route->target_cell = target_cell;
    route->cell_taps = (uint16_t)(BLC_CellTapBit((uint8_t)(target_cell - 1u)) |
                                  BLC_CellTapBit(target_cell));

    if (even_channel) {
        route->low_selector = BLC_BIT_CELL_L_EVEN;
        route->high_selector = BLC_BIT_CELL_H_EVEN;
    } else {
        route->low_selector = BLC_BIT_CELL_L_ODD;
        route->high_selector = BLC_BIT_CELL_H_ODD;
    }

    route->enable = BLC_BIT_EN;
    return BLC_OK;
}

BLC_Result_t BLC_ValidateOutput(const BLC_HandleTypeDef *ctx,
                                uint16_t logical_value)
{
    uint16_t taps;
    bool low_even;
    bool low_odd;
    bool high_even;
    bool high_odd;
    bool en;
    bool expected_low_even;
    bool expected_high_even;

    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }

    if ((logical_value & BLC_RESERVED_MASK) != 0u) {
        ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_RESERVED_BITS;
        return BLC_ILLEGAL_STATE;
    }

    low_even = ((logical_value & BLC_BIT_CELL_L_EVEN) != 0u);
    low_odd = ((logical_value & BLC_BIT_CELL_L_ODD) != 0u);
    high_even = ((logical_value & BLC_BIT_CELL_H_EVEN) != 0u);
    high_odd = ((logical_value & BLC_BIT_CELL_H_ODD) != 0u);
    en = ((logical_value & BLC_BIT_EN) != 0u);
    taps = (uint16_t)(logical_value & BLC_CELL_MASK);

    if (low_even && low_odd) {
        ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_LOW_SELECTOR_CONFLICT;
        return BLC_ILLEGAL_STATE;
    }

    if (high_even && high_odd) {
        ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_HIGH_SELECTOR_CONFLICT;
        return BLC_ILLEGAL_STATE;
    }

    if (taps != 0u) {
        if ((blc_popcount16(taps) != 2u) || !blc_cell_taps_are_adjacent(taps)) {
            ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_CELL_TAP_MASK;
            return BLC_ILLEGAL_STATE;
        }
    }

    if (ctx->route.target_cell != 0u) {
        expected_low_even = ((ctx->route.target_cell % 2u) == 0u);
        expected_high_even = expected_low_even;
        if ((low_even && !expected_low_even) ||
            (low_odd && expected_low_even) ||
            (high_even && !expected_high_even) ||
            (high_odd && expected_high_even)) {
            ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_SELECTOR_PARITY;
            return BLC_ILLEGAL_STATE;
        }
    }

    if (en) {
        const uint16_t required = (uint16_t)(ctx->route.low_selector |
                                            ctx->route.cell_taps |
                                            ctx->route.high_selector);
        if (((logical_value & required) != required) ||
            ((logical_value & (uint16_t)~(required | BLC_BIT_EN)) != 0u)) {
            ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_ENABLE_SEQUENCE;
            return BLC_ILLEGAL_STATE;
        }
    }

    if (((ctx->logical_output & BLC_BIT_EN) != 0u) &&
        ((logical_value & BLC_BIT_EN) != 0u) &&
        ((logical_value & (uint16_t)~BLC_BIT_EN) != ctx->enabled_route_mask)) {
        ((BLC_HandleTypeDef *)ctx)->fault_reason = BLC_FAULT_ROUTE_CHANGE_WHILE_ENABLED;
        return BLC_ILLEGAL_STATE;
    }

    return BLC_OK;
}

BLC_Result_t BLC_Init(BLC_HandleTypeDef *ctx,
                      BLC_HC595_HandleTypeDef *driver,
                      uint32_t step_delay_ms)
{
    if ((ctx == NULL) || (driver == NULL) || (step_delay_ms == 0u)) {
        return BLC_INVALID_ARGUMENT;
    }

    ctx->driver = driver;
    ctx->state = BLC_STATE_IDLE;
    ctx->owner = BLC_OWNER_NONE;
    ctx->route.target_cell = 0u;
    ctx->route.low_selector = 0u;
    ctx->route.cell_taps = 0u;
    ctx->route.high_selector = 0u;
    ctx->route.enable = BLC_BIT_EN;
    ctx->step_delay_ms = step_delay_ms;
    ctx->state_started_ms = 0u;
    ctx->measurement_route_ready = false;
    ctx->timed_sequence_active = false;
    s_timed_ctx = ctx;

    if (!blc_timer_init()) {
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return BLC_DRIVER_ERROR;
    }
    ctx->logical_output = BLC_LOGICAL_IDLE;
    ctx->enabled_route_mask = 0u;
    ctx->fault_reason = BLC_FAULT_NONE;
    ctx->stop_requested = false;
    ctx->pwm_off_confirmed = false;
    ctx->ready_for_pwm = false;
    ctx->measurement_route_active = false;

    if (BLC_HC595_WriteLogical16(driver, BLC_LOGICAL_IDLE) != HAL_OK) {
        blc_enter_fault(ctx, BLC_FAULT_DRIVER);
        return BLC_DRIVER_ERROR;
    }

    return BLC_OK;
}

BLC_Result_t BLC_Start(BLC_HandleTypeDef *ctx, uint8_t target_cell)
{
    BLC_Result_t result;

    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }

    if ((ctx->state != BLC_STATE_IDLE) && (ctx->state != BLC_STATE_COMPLETE)) {
        return BLC_BUSY;
    }

    if (ctx->owner == BLC_OWNER_MEASUREMENT) {
        return BLC_BUSY;
    }

    if (ctx->measurement_route_active) {
        return BLC_BUSY;
    }

    result = BLC_BuildRoute(target_cell, &ctx->route);
    if (result != BLC_OK) {
        blc_enter_fault(ctx, BLC_FAULT_INVALID_CELL);
        return result;
    }

    ctx->owner = BLC_OWNER_BALANCING;

    ctx->stop_requested = false;
    ctx->pwm_off_confirmed = false;
    ctx->ready_for_pwm = false;
    ctx->fault_reason = BLC_FAULT_NONE;
    ctx->logical_output = BLC_LOGICAL_IDLE;
    ctx->enabled_route_mask = 0u;
    ctx->state = BLC_STATE_SET_LOW;
    ctx->state_started_ms = 0u;
    ctx->measurement_route_ready = false;

    const uint16_t sequence[] = {
        ctx->route.low_selector,
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps),
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                   ctx->route.high_selector),
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                   ctx->route.high_selector | ctx->route.enable)
    };
    return blc_start_timed_sequence(ctx, sequence, 4u, false);
}

BLC_Result_t BLC_SelectCellForMeasurement(BLC_HandleTypeDef *ctx,
                                          uint8_t target_cell)
{
    BLC_Route_t route;
    BLC_Result_t result;

    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }
    if ((ctx->state != BLC_STATE_IDLE) && (ctx->state != BLC_STATE_COMPLETE)) {
        return BLC_BUSY;
    }
    if (ctx->measurement_route_active) {
        return BLC_BUSY;
    }
    if (ctx->owner != BLC_OWNER_NONE) {
        return BLC_BUSY;
    }

    result = BLC_BuildRoute(target_cell, &route);
    if (result != BLC_OK) {
        return result;
    }

    /* Validate against the new route.  The validator uses ctx->route for
     * selector parity, so publish the candidate before writing it. */
    ctx->route = route;

    ctx->measurement_route_active = true;
    ctx->owner = BLC_OWNER_MEASUREMENT;
    ctx->measurement_route_ready = false;
    ctx->ready_for_pwm = false;
    ctx->state = BLC_STATE_SET_LOW;

    const uint16_t sequence[] = {
        route.low_selector,
        (uint16_t)(route.low_selector | route.cell_taps),
        (uint16_t)(route.low_selector | route.cell_taps |
                   route.high_selector)
    };
    result = blc_start_timed_sequence(ctx, sequence, 3u, false);
    if (result != BLC_OK) {
        ctx->measurement_route_active = false;
        ctx->owner = BLC_OWNER_NONE;
        ctx->route.target_cell = 0u;
    }
    return result;
}

BLC_Result_t BLC_ClearMeasurementRoute(BLC_HandleTypeDef *ctx)
{
    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }
    if (!ctx->measurement_route_active) {
        return BLC_OK;
    }
    if (!ctx->measurement_route_ready || ctx->timed_sequence_active) {
        return BLC_BUSY;
    }
    if (ctx->logical_output & BLC_BIT_EN) {
        return BLC_ILLEGAL_STATE;
    }

    /* Hide selector transitions from the power-stage inputs. */
    BLC_HC595_SetOutputEnable(ctx->driver, false);

    const uint16_t sequence[] = {
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                   ctx->route.high_selector),
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps),
        ctx->route.low_selector,
        BLC_LOGICAL_IDLE
    };
    ctx->measurement_route_ready = false;
    ctx->state = BLC_STATE_CLEAR_ENABLE;
    return blc_start_timed_sequence(ctx, sequence, 4u, true);
}

BLC_Result_t BLC_SetMeasurementEnable(BLC_HandleTypeDef *ctx, bool enable)
{
    uint16_t output;

    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }
    if (ctx->owner != BLC_OWNER_MEASUREMENT ||
        !ctx->measurement_route_active ||
        !ctx->measurement_route_ready ||
        ctx->timed_sequence_active) {
        return BLC_BUSY;
    }

    output = ctx->logical_output;
    if (enable) {
        const uint16_t required = (uint16_t)(ctx->route.low_selector |
                                             ctx->route.cell_taps |
                                             ctx->route.high_selector);
        if ((output & required) != required) {
            return BLC_ILLEGAL_STATE;
        }
        output = (uint16_t)(required | BLC_BIT_EN);
    } else {
        output = (uint16_t)(output & (uint16_t)~BLC_BIT_EN);
    }

    return blc_write(ctx, output);
}

bool BLC_IsMeasurementEnabled(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) &&
           ((ctx->logical_output & BLC_BIT_EN) != 0u);
}

bool BLC_IsMeasurementRouteReady(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) && ctx->measurement_route_active &&
           ctx->measurement_route_ready && !ctx->timed_sequence_active;
}

BLC_Result_t BLC_BeginTeardown(BLC_HandleTypeDef *ctx)
{
    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }
    if (ctx->timed_sequence_active) {
        return BLC_BUSY;
    }
    if ((ctx->state != BLC_STATE_BALANCING) &&
        (ctx->state != BLC_STATE_SET_LOW) &&
        (ctx->state != BLC_STATE_WAIT_LOW) &&
        (ctx->state != BLC_STATE_SET_CELL) &&
        (ctx->state != BLC_STATE_WAIT_CELL) &&
        (ctx->state != BLC_STATE_SET_HIGH) &&
        (ctx->state != BLC_STATE_WAIT_HIGH)) {
        return BLC_OK;
    }

    /* PWM must already be off; disable HC595 outputs before clearing the
     * active route so no intermediate selector state can reach hardware. */
    BLC_HC595_SetOutputEnable(ctx->driver, false);

    const uint16_t sequence[] = {
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                   ctx->route.high_selector),
        (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps),
        ctx->route.low_selector,
        BLC_LOGICAL_IDLE
    };
    ctx->ready_for_pwm = false;
    ctx->state = BLC_STATE_CLEAR_ENABLE;
    return blc_start_timed_sequence(ctx, sequence, 4u, true);
}

void BLC_Process(BLC_HandleTypeDef *ctx, uint32_t now_ms)
{
    uint16_t value;

    if (ctx == NULL) {
        return;
    }

    /* Do not let the legacy polling FSM insert synchronous latches into a
     * StartCell or measurement sequence owned by TIM2/SPI-DMA. */
    if (ctx->timed_sequence_active) {
        return;
    }

    /* EN is still clear during setup. If PWM is confirmed off, discard the
     * partial route immediately instead of completing setup. */
    if (ctx->stop_requested && ctx->pwm_off_confirmed &&
        (ctx->state >= BLC_STATE_SET_LOW) &&
        (ctx->state <= BLC_STATE_WAIT_HIGH)) {
        if (blc_write(ctx, BLC_LOGICAL_IDLE) == BLC_OK) {
            ctx->route.target_cell = 0u;
            ctx->stop_requested = false;
            ctx->pwm_off_confirmed = false;
            ctx->ready_for_pwm = false;
            blc_advance(ctx, BLC_STATE_COMPLETE, now_ms);
        }
        return;
    }

    switch (ctx->state) {
    case BLC_STATE_IDLE:
    case BLC_STATE_FAULT:
        break;

    case BLC_STATE_COMPLETE:
        blc_advance(ctx, BLC_STATE_IDLE, now_ms);
        break;

    case BLC_STATE_SET_LOW:
        if (blc_write(ctx, ctx->route.low_selector) == BLC_OK) {
            blc_advance(ctx, BLC_STATE_WAIT_LOW, now_ms);
        }
        break;

    case BLC_STATE_WAIT_LOW:
        if (blc_elapsed(now_ms, ctx->state_started_ms, ctx->step_delay_ms)) {
            blc_advance(ctx, BLC_STATE_SET_CELL, now_ms);
        }
        break;

    case BLC_STATE_SET_CELL:
        value = (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps);
        if (blc_write(ctx, value) == BLC_OK) {
            blc_advance(ctx, BLC_STATE_WAIT_CELL, now_ms);
        }
        break;

    case BLC_STATE_WAIT_CELL:
        if (blc_elapsed(now_ms, ctx->state_started_ms, ctx->step_delay_ms)) {
            blc_advance(ctx, BLC_STATE_SET_HIGH, now_ms);
        }
        break;

    case BLC_STATE_SET_HIGH:
        value = (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                           ctx->route.high_selector);
        if (blc_write(ctx, value) == BLC_OK) {
            blc_advance(ctx, BLC_STATE_WAIT_HIGH, now_ms);
        }
        break;

    case BLC_STATE_WAIT_HIGH:
        if (blc_elapsed(now_ms, ctx->state_started_ms, ctx->step_delay_ms)) {
            blc_advance(ctx, BLC_STATE_SET_ENABLE, now_ms);
        }
        break;

    case BLC_STATE_SET_ENABLE:
        value = (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                           ctx->route.high_selector | ctx->route.enable);
        if (blc_write(ctx, value) == BLC_OK) {
            ctx->ready_for_pwm = true;
            blc_advance(ctx, BLC_STATE_BALANCING, now_ms);
        }
        break;

    case BLC_STATE_BALANCING:
        if (ctx->stop_requested) {
            ctx->ready_for_pwm = false;
            if (ctx->pwm_off_confirmed) {
                blc_advance(ctx, BLC_STATE_CLEAR_ENABLE, now_ms);
            }
        }
        break;

    case BLC_STATE_CLEAR_ENABLE:
        value = (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps |
                           ctx->route.high_selector);
        if (blc_write(ctx, value) == BLC_OK) {
            blc_advance(ctx, BLC_STATE_WAIT_ENABLE_OFF, now_ms);
        }
        break;

    case BLC_STATE_WAIT_ENABLE_OFF:
        if (blc_elapsed(now_ms, ctx->state_started_ms, ctx->step_delay_ms)) {
            blc_advance(ctx, BLC_STATE_CLEAR_HIGH, now_ms);
        }
        break;

    case BLC_STATE_CLEAR_HIGH:
        value = (uint16_t)(ctx->route.low_selector | ctx->route.cell_taps);
        if (blc_write(ctx, value) == BLC_OK) {
            blc_advance(ctx, BLC_STATE_WAIT_HIGH_OFF, now_ms);
        }
        break;

    case BLC_STATE_WAIT_HIGH_OFF:
        if (blc_elapsed(now_ms, ctx->state_started_ms, ctx->step_delay_ms)) {
            blc_advance(ctx, BLC_STATE_CLEAR_CELL, now_ms);
        }
        break;

    case BLC_STATE_CLEAR_CELL:
        if (blc_write(ctx, ctx->route.low_selector) == BLC_OK) {
            blc_advance(ctx, BLC_STATE_WAIT_CELL_OFF, now_ms);
        }
        break;

    case BLC_STATE_WAIT_CELL_OFF:
        if (blc_elapsed(now_ms, ctx->state_started_ms, ctx->step_delay_ms)) {
            blc_advance(ctx, BLC_STATE_CLEAR_LOW, now_ms);
        }
        break;

    case BLC_STATE_CLEAR_LOW:
        if (blc_write(ctx, BLC_LOGICAL_IDLE) == BLC_OK) {
            ctx->route.target_cell = 0u;
            ctx->stop_requested = false;
            ctx->pwm_off_confirmed = false;
            blc_advance(ctx, BLC_STATE_COMPLETE, now_ms);
        }
        break;

    default:
        blc_enter_fault(ctx, BLC_FAULT_BAD_CONTEXT);
        break;
    }
}

BLC_Result_t BLC_RequestStop(BLC_HandleTypeDef *ctx)
{
    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }

    if ((ctx->state == BLC_STATE_IDLE) || (ctx->state == BLC_STATE_COMPLETE)) {
        return BLC_OK;
    }

    if (ctx->state == BLC_STATE_FAULT) {
        return BLC_ILLEGAL_STATE;
    }

    ctx->stop_requested = true;
    ctx->pwm_off_confirmed = false;
    ctx->ready_for_pwm = false;
    return BLC_OK;
}

BLC_Result_t BLC_ConfirmPwmOff(BLC_HandleTypeDef *ctx)
{
    if (ctx == NULL) {
        return BLC_INVALID_ARGUMENT;
    }

    if ((ctx->state == BLC_STATE_IDLE) || (ctx->state == BLC_STATE_COMPLETE)) {
        return BLC_OK;
    }

    if (ctx->state == BLC_STATE_FAULT) {
        return BLC_ILLEGAL_STATE;
    }

    if (!ctx->stop_requested) {
        return BLC_ILLEGAL_STATE;
    }

    ctx->pwm_off_confirmed = true;
    return BLC_OK;
}

void BLC_ForceSafeState(BLC_HandleTypeDef *ctx)
{
    if (ctx != NULL) {
        blc_timer_stop();
        ctx->timed_sequence_active = false;
        if (ctx->driver != NULL) {
            HC595_AbortAsync(ctx->driver->driver);
        }
    }
    blc_enter_fault(ctx, BLC_FAULT_NONE);
    if (ctx != NULL) {
        ctx->owner = BLC_OWNER_NONE;
    }
}

BLC_Result_t BLC_RecoverSafeState(BLC_HandleTypeDef *ctx,
                                  uint32_t step_delay_ms)
{
    if (ctx == NULL || ctx->driver == NULL || step_delay_ms == 0U) {
        return BLC_INVALID_ARGUMENT;
    }
    BLC_ForceSafeState(ctx);
    if (BLC_HC595_Init(ctx->driver) != HAL_OK) {
        return BLC_DRIVER_ERROR;
    }
    return BLC_Init(ctx, ctx->driver, step_delay_ms);
}

bool BLC_IsIdle(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) &&
           ((ctx->state == BLC_STATE_IDLE) || (ctx->state == BLC_STATE_COMPLETE));
}

bool BLC_IsReadyForPwm(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) && ctx->ready_for_pwm &&
           (ctx->state == BLC_STATE_BALANCING);
}

bool BLC_IsBalancing(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) && (ctx->state == BLC_STATE_BALANCING);
}

BLC_State_t BLC_GetState(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) ? ctx->state : BLC_STATE_FAULT;
}

BLC_FaultReason_t BLC_GetFaultReason(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) ? ctx->fault_reason : BLC_FAULT_BAD_CONTEXT;
}

uint16_t BLC_GetLogicalOutput(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) ? ctx->logical_output : BLC_LOGICAL_IDLE;
}

BLC_RouteOwner_t BLC_GetOwner(const BLC_HandleTypeDef *ctx)
{
    return (ctx != NULL) ? ctx->owner : BLC_OWNER_NONE;
}
