#ifndef BLC_ROUTE_H
#define BLC_ROUTE_H

#include "blc_bits.h"
#include "blc_hc595_adapter.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum
{
    BLC_OK = 0,
    BLC_BUSY,
    BLC_INVALID_ARGUMENT,
    BLC_INVALID_CELL,
    BLC_DRIVER_ERROR,
    BLC_ILLEGAL_STATE
} BLC_Result_t;

typedef enum
{
    BLC_STATE_IDLE = 0,
    BLC_STATE_SET_LOW,
    BLC_STATE_WAIT_LOW,
    BLC_STATE_SET_CELL,
    BLC_STATE_WAIT_CELL,
    BLC_STATE_SET_HIGH,
    BLC_STATE_WAIT_HIGH,
    BLC_STATE_SET_ENABLE,
    BLC_STATE_BALANCING,
    BLC_STATE_CLEAR_ENABLE,
    BLC_STATE_WAIT_ENABLE_OFF,
    BLC_STATE_CLEAR_HIGH,
    BLC_STATE_WAIT_HIGH_OFF,
    BLC_STATE_CLEAR_CELL,
    BLC_STATE_WAIT_CELL_OFF,
    BLC_STATE_CLEAR_LOW,
    BLC_STATE_COMPLETE,
    BLC_STATE_FAULT
} BLC_State_t;

typedef enum
{
    BLC_FAULT_NONE = 0,
    BLC_FAULT_BAD_CONTEXT,
    BLC_FAULT_INVALID_CELL,
    BLC_FAULT_RESERVED_BITS,
    BLC_FAULT_LOW_SELECTOR_CONFLICT,
    BLC_FAULT_HIGH_SELECTOR_CONFLICT,
    BLC_FAULT_ENABLE_SEQUENCE,
    BLC_FAULT_CELL_TAP_MASK,
    BLC_FAULT_SELECTOR_PARITY,
    BLC_FAULT_ROUTE_CHANGE_WHILE_ENABLED,
    BLC_FAULT_DRIVER
} BLC_FaultReason_t;

typedef enum
{
    BLC_OWNER_NONE = 0,
    BLC_OWNER_MEASUREMENT,
    BLC_OWNER_BALANCING,
    BLC_OWNER_TEST
} BLC_RouteOwner_t;

typedef struct
{
    uint8_t target_cell;
    uint16_t low_selector;
    uint16_t cell_taps;
    uint16_t high_selector;
    uint16_t enable;
} BLC_Route_t;

#define BLC_MAX_TIMED_STEPS 5u

typedef struct
{
    BLC_HC595_HandleTypeDef *driver;
    BLC_State_t state;
    BLC_Route_t route;
    uint32_t step_delay_ms;
    uint32_t state_started_ms;
    uint16_t logical_output;
    uint16_t enabled_route_mask;
    BLC_FaultReason_t fault_reason;
    bool stop_requested;
    bool pwm_off_confirmed;
    bool ready_for_pwm;
    bool measurement_route_active;
    bool measurement_route_ready;
    bool timed_sequence_active;
    bool timed_teardown;
    BLC_RouteOwner_t owner;
    uint8_t timed_step_index;
    uint8_t timed_step_count;
    uint16_t timed_step_values[BLC_MAX_TIMED_STEPS];
    uint32_t timed_sequence_t0_us;
    uint32_t timed_next_latch_us;
} BLC_HandleTypeDef;

BLC_Result_t BLC_BuildRoute(uint8_t target_cell, BLC_Route_t *route);
BLC_Result_t BLC_ValidateOutput(const BLC_HandleTypeDef *ctx,
                                uint16_t logical_value);
BLC_Result_t BLC_Init(BLC_HandleTypeDef *ctx,
                      BLC_HC595_HandleTypeDef *driver,
                      uint32_t step_delay_ms);
BLC_Result_t BLC_Start(BLC_HandleTypeDef *ctx, uint8_t target_cell);
BLC_Result_t BLC_SelectCellForMeasurement(BLC_HandleTypeDef *ctx,
                                          uint8_t target_cell);
BLC_Result_t BLC_ClearMeasurementRoute(BLC_HandleTypeDef *ctx);
BLC_Result_t BLC_SetMeasurementEnable(BLC_HandleTypeDef *ctx, bool enable);
bool BLC_IsMeasurementEnabled(const BLC_HandleTypeDef *ctx);
BLC_Result_t BLC_BeginTeardown(BLC_HandleTypeDef *ctx);
bool BLC_IsMeasurementRouteReady(const BLC_HandleTypeDef *ctx);
void BLC_TimerEvent(void);
void BLC_Process(BLC_HandleTypeDef *ctx, uint32_t now_ms);
BLC_Result_t BLC_RequestStop(BLC_HandleTypeDef *ctx);
BLC_Result_t BLC_ConfirmPwmOff(BLC_HandleTypeDef *ctx);
void BLC_ForceSafeState(BLC_HandleTypeDef *ctx);

/* Reinitialize the route driver after a forced-safe fault state. */
BLC_Result_t BLC_RecoverSafeState(BLC_HandleTypeDef *ctx,
                                  uint32_t step_delay_ms);
bool BLC_IsIdle(const BLC_HandleTypeDef *ctx);
bool BLC_IsReadyForPwm(const BLC_HandleTypeDef *ctx);
bool BLC_IsBalancing(const BLC_HandleTypeDef *ctx);
BLC_State_t BLC_GetState(const BLC_HandleTypeDef *ctx);
BLC_FaultReason_t BLC_GetFaultReason(const BLC_HandleTypeDef *ctx);
uint16_t BLC_GetLogicalOutput(const BLC_HandleTypeDef *ctx);
BLC_RouteOwner_t BLC_GetOwner(const BLC_HandleTypeDef *ctx);

#endif /* BLC_ROUTE_H */
