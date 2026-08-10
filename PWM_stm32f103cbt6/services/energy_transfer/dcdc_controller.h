#ifndef DCDC_CONTROLLER_H
#define DCDC_CONTROLLER_H

#include <stdbool.h>
#include <stdint.h>

#include "dcdc_config.h"
#include "dcdc_current.h"
#include "dcdc_voltage.h"

typedef enum
{
    DCDC_CONTROL_MODE_OPEN_LOOP = 0,
    DCDC_CONTROL_MODE_CC,
    DCDC_CONTROL_MODE_CC_CV
} DCDC_ControlMode_t;

typedef enum
{
    DCDC_CONTROLLER_OK = 0,
    DCDC_CONTROLLER_INVALID,
    DCDC_CONTROLLER_OVERVOLTAGE,
    DCDC_CONTROLLER_OVERCURRENT
} DCDC_ControllerResult_t;

typedef struct
{
    DCDC_ControlMode_t mode;
    int32_t current_reference_ma;
    int32_t current_reference_limit_ma;
    uint16_t duty_command_permille;
    bool voltage_protection_trip;
    bool current_protection_trip;
} DCDC_ControllerStatus_t;

/**
 * @brief Initialize the CC/CV controller from validated configuration.
 * @param config  Runtime gains and limits; NULL/invalid config fails.
 * @return true on success; false when configuration is invalid.
 */
bool DCDC_ControllerInit(const DCDC_RuntimeConfig_t *config);

/**
 * @brief Apply controller configuration while the power stage is idle.
 * @param config  Candidate validated configuration.
 * @return true when accepted; false when invalid.
 * @sideeffect Rebuilds both PI instances and resets their history.
 */
bool DCDC_ControllerSetConfig(const DCDC_RuntimeConfig_t *config);

/**
 * @brief Select OPEN_LOOP, CC, or cascaded CC_CV operation.
 * @param mode  Requested controller mode.
 * @return true when the mode is supported.
 * @sideeffect Resets both PI integrators.
 */
bool DCDC_ControllerSetMode(DCDC_ControlMode_t mode);

/**
 * @brief Set inner current-loop reference.
 * @param current_reference_ma  Requested current in milliamperes.
 * @return true when within configured current limit.
 */
bool DCDC_ControllerSetCurrentReference(int32_t current_reference_ma);

/**
 * @brief Set outer voltage-loop reference.
 * @param voltage_setpoint_mv  Requested DCDC Vout in millivolts.
 * @return true when non-negative and accepted.
 * @sideeffect Resets the voltage PI integrator.
 */
bool DCDC_ControllerSetVoltageSetpoint(int32_t voltage_setpoint_mv);

/**
 * @brief Reset both loops and force the calculated duty to zero.
 */
void DCDC_ControllerReset(void);

/**
 * @brief Copy active controller configuration.
 * @param config  Destination; NULL returns false.
 * @return true when copied.
 */
bool DCDC_ControllerGetConfig(DCDC_RuntimeConfig_t *config);

/**
 * @brief Copy controller status and protection indicators.
 * @param status  Destination; NULL returns false.
 * @return true when copied.
 */
bool DCDC_ControllerGetStatus(DCDC_ControllerStatus_t *status);

/**
 * @brief Read the clamped duty command calculated by the controller.
 * @return Duty in permille, within the configured 0..450 range.
 */
uint16_t DCDC_ControllerGetDutyCommandPermille(void);

/** @brief Run the division-free 10 kHz inner current-loop path. */
DCDC_ControllerResult_t DCDC_ControllerFastCurrentTick(uint16_t current_raw,
                                                        uint16_t voltage_raw);

/** @brief Run the 500 Hz outer voltage loop with a soft-start current limit. */
DCDC_ControllerResult_t DCDC_ControllerSlowVoltageTick(uint16_t voltage_raw,
                                                        int32_t current_limit_ma);

#endif
