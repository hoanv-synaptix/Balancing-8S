#include "blc_hc595_adapter.h"
#include "blc_route.h"
#include "blc_control.h"
#include "logger.h"

#include <stdio.h>
#include <stdlib.h>

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static uint16_t s_physical_history[64];
static size_t s_physical_count;
TIM_HandleTypeDef htim2 = { .Instance = TIM2 };

bool logger_log(logger_level_t level, const char *tag, const char *format, ...)
{
    (void)level; (void)tag; (void)format; return true;
}


static void fail(const char *message, unsigned line)
{
    fprintf(stderr, "FAIL line %u: %s\n", line, message);
    exit(EXIT_FAILURE);
}

#define CHECK(condition, message) \
    do { if (!(condition)) fail((message), __LINE__); } while (0)

/* Generic HC595 test doubles. The adapter is the unit under test. */
HAL_StatusTypeDef HC595_Init(HC595_HandleTypeDef *dev)
{
    (void)dev;
    s_physical_count = 0u;
    return HAL_OK;
}

void HC595_SetOutputEnable(HC595_HandleTypeDef *dev, bool enable)
{
    (void)dev;
    (void)enable;
}

HAL_StatusTypeDef HC595_WritePhysical16(HC595_HandleTypeDef *dev,
                                        uint16_t physical_value)
{
    (void)dev;
    CHECK(s_physical_count < ARRAY_SIZE(s_physical_history),
          "physical history overflow");
    s_physical_history[s_physical_count++] = physical_value;
    return HAL_OK;
}

HAL_StatusTypeDef HC595_StartWritePhysical16Async(HC595_HandleTypeDef *dev,
                                                  uint16_t physical_value)
{
    (void)dev;
    CHECK(s_physical_count < ARRAY_SIZE(s_physical_history),
          "physical history overflow");
    s_physical_history[s_physical_count++] = physical_value;
    if (dev->tx_complete_callback != NULL) {
        if (s_physical_count > 1u) {
            htim2.Counter += 10000u;
        }
        dev->tx_complete_callback(dev);
    }
    return HAL_OK;
}

bool HC595_IsBusy(const HC595_HandleTypeDef *dev)
{
    (void)dev;
    return false;
}

void HC595_OnTxComplete(HC595_HandleTypeDef *dev) { (void)dev; }
void HC595_AbortAsync(HC595_HandleTypeDef *dev) { (void)dev; }

HAL_StatusTypeDef HC595_WriteLogical16(HC595_HandleTypeDef *dev,
                                       uint16_t logical_value)
{
    (void)dev;
    (void)logical_value;
    return HAL_OK;
}

uint16_t HC595_MapLogicalToPhysical(const HC595_HandleTypeDef *dev,
                                    uint16_t logical_value)
{
    (void)dev;
    return logical_value;
}

void HC595_ForceSafe(HC595_HandleTypeDef *dev)
{
    (void)dev;
}

static uint16_t expected_physical_for_channel(uint8_t channel)
{
    const uint16_t cell_mask = (uint16_t)(1u << (channel - 1u)) |
                               (uint16_t)(1u << channel);
    const uint16_t low = ((channel % 2u) == 0u)
        ? BLC_BIT_CELL_L_EVEN : BLC_BIT_CELL_L_ODD;
    const uint16_t high = ((channel % 2u) == 0u)
        ? BLC_BIT_CELL_H_EVEN : BLC_BIT_CELL_H_ODD;
    return BLC_HC595_MapLogicalToPhysical((uint16_t)(cell_mask | low | high |
                                                      BLC_BIT_EN));
}

static uint16_t expected_logical_for_channel(uint8_t channel)
{
    const uint16_t cell_mask = (uint16_t)(1u << (channel - 1u)) |
                               (uint16_t)(1u << channel);
    const uint16_t low = ((channel % 2u) == 0u)
        ? BLC_BIT_CELL_L_EVEN : BLC_BIT_CELL_L_ODD;
    const uint16_t high = ((channel % 2u) == 0u)
        ? BLC_BIT_CELL_H_EVEN : BLC_BIT_CELL_H_ODD;
    return (uint16_t)(cell_mask | low | high | BLC_BIT_EN);
}

static void test_each_signal_maps_to_one_q(void)
{
    static const uint16_t logical_signals[] = {
        BLC_BIT_CELL0, BLC_BIT_CELL1, BLC_BIT_CELL2, BLC_BIT_CELL3,
        BLC_BIT_CELL4, BLC_BIT_CELL5, BLC_BIT_CELL6, BLC_BIT_CELL7,
        BLC_BIT_CELL8, BLC_BIT_CELL_L_EVEN, BLC_BIT_CELL_L_ODD,
        BLC_BIT_CELL_H_EVEN, BLC_BIT_CELL_H_ODD, BLC_BIT_EN
    };
    static const uint16_t physical_signals[] = {
        HC595_U800_Q0, HC595_U800_Q1, HC595_U800_Q2, HC595_U800_Q3,
        HC595_U800_Q4, HC595_U800_Q5, HC595_U800_Q6, HC595_U800_Q7,
        HC595_U801_Q0, HC595_U801_Q1, HC595_U801_Q2, HC595_U801_Q3,
        HC595_U801_Q4, HC595_U801_Q5
    };

    CHECK(ARRAY_SIZE(logical_signals) == ARRAY_SIZE(physical_signals),
          "signal mapping table size mismatch");
    for (size_t i = 0u; i < ARRAY_SIZE(logical_signals); i++) {
        CHECK(BLC_HC595_MapLogicalToPhysical(logical_signals[i]) ==
                  physical_signals[i], "logical signal maps to wrong Q");
    }
}

static void test_all_cell_routes(void)
{
    HC595_HandleTypeDef generic = {0};
    BLC_Route_t route;
    BLC_HC595_HandleTypeDef adapter = { .driver = &generic };
    BLC_HandleTypeDef ctx = {0};

    CHECK(BLC_Init(&ctx, &adapter, 10u) == BLC_OK,
          "BLC init failed");
    CHECK(htim2.Init.Prescaler == 71u && htim2.Init.Period == 0xFFFFu,
          "BLC timer is not configured for 1 MHz free-running timing");
    for (uint8_t target = 1u; target <= 8u; target++) {
        CHECK(BLC_BuildRoute(target, &route) == BLC_OK,
              "valid target rejected");
        CHECK((route.cell_taps != 0u) &&
                  ((route.cell_taps & (route.cell_taps - 1u)) != 0u),
              "route does not select two cells");
        CHECK((route.cell_taps & BLC_CELL_MASK) == route.cell_taps,
              "route selects an out-of-range cell");
        CHECK((route.low_selector & BLC_LOW_SELECTOR_MASK) != 0u,
              "route has no low selector");
        CHECK((route.high_selector & BLC_HIGH_SELECTOR_MASK) != 0u,
              "route has no high selector");
        CHECK((route.low_selector & BLC_LOW_SELECTOR_MASK) !=
                  (route.high_selector & BLC_HIGH_SELECTOR_MASK),
              "low and high selector masks are duplicated");
        CHECK((uint16_t)(route.cell_taps | route.low_selector |
                         route.high_selector | route.enable) ==
                  expected_logical_for_channel(target),
              "channel logical route has wrong taps or parity");
        CHECK(BLC_HC595_MapLogicalToPhysical((uint16_t)(route.cell_taps |
                  route.low_selector | route.high_selector | route.enable)) ==
                  expected_physical_for_channel(target),
              "cell route maps to wrong physical outputs");
    }
    CHECK(BLC_BuildRoute(0u, &route) == BLC_INVALID_CELL,
          "cell zero accepted");
    CHECK(BLC_BuildRoute(9u, &route) == BLC_INVALID_CELL,
          "cell nine accepted");
}

static void test_sequence_has_no_overlap(void)
{
    HC595_HandleTypeDef generic = {0};
    BLC_HC595_HandleTypeDef adapter = { .driver = &generic };
    BLC_HandleTypeDef ctx = {0};

    CHECK(BLC_Init(&ctx, &adapter, 10u) == BLC_OK,
          "BLC sequence init failed");
    for (uint8_t target = 1u; target <= 8u; target++) {
        BLC_Route_t route;
        CHECK(BLC_BuildRoute(target, &route) == BLC_OK,
              "route build failed");
        ctx.route = route;
        ctx.logical_output = BLC_LOGICAL_IDLE;

        const uint16_t setup_values[] = {
            route.low_selector,
            (uint16_t)(route.low_selector | route.cell_taps),
            (uint16_t)(route.low_selector | route.cell_taps |
                       route.high_selector),
            (uint16_t)(route.low_selector | route.cell_taps |
                       route.high_selector | route.enable)
        };
        for (size_t i = 0u; i < ARRAY_SIZE(setup_values); i++) {
            CHECK(BLC_ValidateOutput(&ctx, setup_values[i]) == BLC_OK,
                  "valid setup sequence rejected");
            CHECK((setup_values[i] & BLC_RESERVED_MASK) == 0u,
                  "reserved bit asserted");
            CHECK(((setup_values[i] & BLC_LOW_SELECTOR_MASK) == 0u) ||
                      ((setup_values[i] & BLC_LOW_SELECTOR_MASK) !=
                       BLC_LOW_SELECTOR_MASK),
                  "both low selectors asserted");
            CHECK(((setup_values[i] & BLC_HIGH_SELECTOR_MASK) == 0u) ||
                      ((setup_values[i] & BLC_HIGH_SELECTOR_MASK) !=
                       BLC_HIGH_SELECTOR_MASK),
                  "both high selectors asserted");
        }
    }
}

static void test_illegal_combinations_rejected(void)
{
    HC595_HandleTypeDef generic = {0};
    BLC_HC595_HandleTypeDef adapter = { .driver = &generic };
    BLC_HandleTypeDef ctx = {0};
    BLC_Route_t route;

    CHECK(BLC_Init(&ctx, &adapter, 10u) == BLC_OK,
          "BLC validation init failed");
    CHECK(BLC_BuildRoute(1u, &route) == BLC_OK, "route build failed");
    ctx.route = route;

    CHECK(BLC_ValidateOutput(&ctx, (uint16_t)(BLC_BIT_CELL_L_EVEN |
              BLC_BIT_CELL_L_ODD)) == BLC_ILLEGAL_STATE,
          "both low selectors accepted");
    CHECK(BLC_ValidateOutput(&ctx, (uint16_t)(BLC_BIT_CELL_H_EVEN |
              BLC_BIT_CELL_H_ODD)) == BLC_ILLEGAL_STATE,
          "both high selectors accepted");
    CHECK(BLC_ValidateOutput(&ctx, (uint16_t)(BLC_BIT_CELL0 |
              BLC_BIT_CELL2)) == BLC_ILLEGAL_STATE,
          "non-adjacent cell taps accepted");
    CHECK(BLC_ValidateOutput(&ctx, (uint16_t)(BLC_BIT_CELL_L_EVEN |
              BLC_BIT_CELL_H_EVEN)) == BLC_ILLEGAL_STATE,
          "wrong selector parity accepted");
    CHECK(BLC_ValidateOutput(&ctx, BLC_BIT(15)) == BLC_ILLEGAL_STATE,
          "reserved bit accepted");
}

static void test_fsm_writes_only_expected_route_masks(void)
{
    HC595_HandleTypeDef generic = {0};
    BLC_HC595_HandleTypeDef adapter = { .driver = &generic };
    BLC_HandleTypeDef ctx = {0};

    CHECK(BLC_Init(&ctx, &adapter, 10u) == BLC_OK,
          "FSM init failed");
    for (uint8_t target = 1u; target <= 8u; target++) {
        BLC_Route_t route;
        CHECK(BLC_BuildRoute(target, &route) == BLC_OK,
              "FSM route build failed");

        s_physical_count = 0u;
        CHECK(BLC_Start(&ctx, target) == BLC_OK, "FSM start failed");

        /* The timer sequence emits one frame immediately and one frame per
         * timer event. The fourth event completes the EN step. */
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();

        const uint16_t logical_setup[] = {
            route.low_selector,
            (uint16_t)(route.low_selector | route.cell_taps),
            (uint16_t)(route.low_selector | route.cell_taps |
                       route.high_selector),
            (uint16_t)(route.low_selector | route.cell_taps |
                       route.high_selector | route.enable)
        };
        CHECK(s_physical_count == ARRAY_SIZE(logical_setup),
              "FSM emitted an unexpected number of setup writes");
        for (size_t i = 0u; i < ARRAY_SIZE(logical_setup); i++) {
            CHECK(s_physical_history[i] ==
                      BLC_HC595_MapLogicalToPhysical(logical_setup[i]),
                  "FSM setup write selected wrong Q outputs");
        }
        CHECK(BLC_IsReadyForPwm(&ctx),
              "FSM did not become ready after EN");

        s_physical_count = 0u;
        CHECK(BLC_BeginTeardown(&ctx) == BLC_OK,
              "FSM teardown start failed");
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();

        const uint16_t logical_clear[] = {
            (uint16_t)(route.low_selector | route.cell_taps |
                       route.high_selector),
            (uint16_t)(route.low_selector | route.cell_taps),
            route.low_selector,
            BLC_LOGICAL_IDLE
        };
        CHECK(s_physical_count == ARRAY_SIZE(logical_clear),
              "FSM emitted an unexpected number of clear writes");
        for (size_t i = 0u; i < ARRAY_SIZE(logical_clear); i++) {
            CHECK(s_physical_history[i] ==
                      BLC_HC595_MapLogicalToPhysical(logical_clear[i]),
                  "FSM clear write selected wrong Q outputs");
        }
        CHECK(BLC_IsIdle(&ctx), "FSM did not return to idle");
    }
}

static void test_measurement_route_is_passive_and_exclusive(void)
{
    HC595_HandleTypeDef generic = {0};
    BLC_HC595_HandleTypeDef adapter = { .driver = &generic };
    BLC_HandleTypeDef ctx = {0};

    CHECK(BLC_Init(&ctx, &adapter, 10u) == BLC_OK,
          "measurement init failed");
    for (uint8_t target = 1u; target <= 8u; target++) {
        BLC_Route_t route;
        CHECK(BLC_BuildRoute(target, &route) == BLC_OK,
              "measurement route build failed");
        CHECK(BLC_SelectCellForMeasurement(&ctx, target) == BLC_OK,
              "measurement route select failed");
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();
        CHECK(ctx.measurement_route_active,
              "measurement route was not marked active");
        CHECK((ctx.logical_output & BLC_BIT_EN) == 0u,
              "measurement route asserted EN");
        CHECK(ctx.logical_output == (uint16_t)(route.low_selector |
              route.cell_taps | route.high_selector),
              "measurement route selected unexpected outputs");
        CHECK(BLC_Start(&ctx, target) == BLC_BUSY,
              "balancing start accepted while measurement route active");
        CHECK(BLC_SelectCellForMeasurement(&ctx, target) == BLC_BUSY,
              "second measurement route accepted without clear");
        CHECK(BLC_ClearMeasurementRoute(&ctx) == BLC_OK,
              "measurement route clear failed");
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();
        BLC_TimerEvent();
        CHECK(ctx.logical_output == BLC_LOGICAL_IDLE,
              "measurement clear did not produce idle output");
        CHECK(!ctx.measurement_route_active,
              "measurement route remained active after clear");
    }
}

static void test_polling_cannot_latch_during_timed_sequence(void)
{
    HC595_HandleTypeDef generic = {0};
    BLC_HC595_HandleTypeDef adapter = { .driver = &generic };
    BLC_HandleTypeDef ctx = {0};

    CHECK(BLC_Init(&ctx, &adapter, 10u) == BLC_OK,
          "exclusive-owner init failed");
    s_physical_count = 0u;
    CHECK(BLC_Start(&ctx, 1u) == BLC_OK,
          "exclusive-owner start failed");

    const BLC_State_t state_before = ctx.state;
    const uint8_t step_before = ctx.timed_step_index;
    BLC_Process(&ctx, 0u);
    BLC_Process(&ctx, 1u);
    BLC_Process(&ctx, 100u);
    CHECK(s_physical_count == 1u,
          "polling FSM inserted a frame during timed setup");
    CHECK(ctx.state == state_before && ctx.timed_step_index == step_before,
          "polling FSM changed timed sequence state");

    BLC_TimerEvent();
    CHECK(s_physical_count == 2u,
          "timed owner did not emit the next frame");
    BLC_Process(&ctx, 101u);
    CHECK(s_physical_count == 2u,
          "polling FSM inserted a frame after timed event");
}

static void test_evaluate_threshold_boundaries(void)
{
    const uint16_t below[BLC_CONTROL_CELL_COUNT] =
        {1000u, 1061u, 1008u, 1009u, 1007u, 1004u, 1002u, 1003u};
    const uint16_t equal[BLC_CONTROL_CELL_COUNT] =
        {1000u, 1062u, 1008u, 1009u, 1007u, 1004u, 1002u, 1003u};
    const uint16_t above[BLC_CONTROL_CELL_COUNT] =
        {1000u, 1063u, 1008u, 1009u, 1007u, 1004u, 1002u, 1003u};
    uint16_t min_value, max_value, delta;
    uint8_t min_index, max_index;

    CHECK(BLC_Control_EvaluateRaw(below, &min_value, &max_value, &delta,
                                  &min_index, &max_index),
          "below-threshold evaluation failed");
    CHECK(delta < BLC_DELTA_THRESHOLD_RAW && min_index == 0u && max_index == 1u,
          "below-threshold min/max result incorrect");

    CHECK(BLC_Control_EvaluateRaw(equal, &min_value, &max_value, &delta,
                                  &min_index, &max_index),
          "equal-threshold evaluation failed");
    CHECK(delta == BLC_DELTA_THRESHOLD_RAW,
          "equal-threshold delta incorrect");

    CHECK(BLC_Control_EvaluateRaw(above, &min_value, &max_value, &delta,
                                  &min_index, &max_index),
          "above-threshold evaluation failed");
    CHECK(delta > BLC_DELTA_THRESHOLD_RAW && min_index == 0u && max_index == 1u,
          "above-threshold min/max result incorrect");
}

int main(void)
{
    test_each_signal_maps_to_one_q();
    test_all_cell_routes();
    test_sequence_has_no_overlap();
    test_illegal_combinations_rejected();
    test_fsm_writes_only_expected_route_masks();
    test_measurement_route_is_passive_and_exclusive();
    test_polling_cannot_latch_during_timed_sequence();
    test_evaluate_threshold_boundaries();
    printf("BLC/HC595 host tests: PASS\n");
    return EXIT_SUCCESS;
}
