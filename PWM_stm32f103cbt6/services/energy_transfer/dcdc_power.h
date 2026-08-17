#ifndef DCDC_POWER_H
#define DCDC_POWER_H

#include <stdbool.h>
#include <stdint.h>

#include "dcdc_config.h"

typedef enum
{
    DCDC_STATE_IDLE = 0,
    DCDC_STATE_OFFSET_CAL,
    DCDC_STATE_OPEN_LOOP,
    DCDC_STATE_CC_START,
    DCDC_STATE_CC_RUN,
    DCDC_STATE_CV_RUN,
    DCDC_STATE_STOPPING,
    DCDC_STATE_MEASUREMENT_GAP,
    DCDC_STATE_PROTECTION_RECOVERY,
    DCDC_STATE_FAULT
} DCDC_State_t;

typedef enum
{
    DCDC_MODE_OPEN_LOOP = 0,
    DCDC_MODE_CC,
    DCDC_MODE_CC_CV
} DCDC_PowerMode_t;

typedef enum
{
    DCDC_FAULT_NONE = 0,
    DCDC_FAULT_CONFIG,
    DCDC_FAULT_ADC,
    DCDC_FAULT_OVERVOLTAGE,
    DCDC_FAULT_OVERCURRENT,
    DCDC_FAULT_STARTUP_TIMEOUT,
    DCDC_FAULT_STOP_TIMEOUT,
    DCDC_FAULT_PWM,
    DCDC_FAULT_EXTERNAL_INTERLOCK
} DCDC_Fault_t;

typedef struct
{
    DCDC_State_t state;
    DCDC_PowerMode_t mode;
    DCDC_Fault_t fault;
    uint16_t duty_permille;
    int32_t current_reference_ma;
    int32_t current_reference_limit_ma;
    uint32_t state_timestamp_ms;
    uint8_t protection_trip_count;
    DCDC_Fault_t last_protection_fault;
    bool protection_lockout;
    uint32_t recovery_remaining_ms;
} DCDC_PowerStatus_t;

const char *DCDC_StateToString(DCDC_State_t state);
const char *DCDC_ModeToString(DCDC_PowerMode_t mode);
const char *DCDC_FaultToString(DCDC_Fault_t fault);

/** @brief Initialize DCDC state machine with PWM output disabled. */
bool DCDC_PowerInit(void);

/** @brief Set operating mode while DCDC is idle. @param mode Requested mode. */
bool DCDC_PowerSetMode(DCDC_PowerMode_t mode);

/**
 * @brief Apply validated runtime limits while idle.
 * @param config Candidate configuration.
 * @return true if accepted, otherwise false.
 */
bool DCDC_PowerSetConfig(const DCDC_RuntimeConfig_t *config);

/**
 * @brief Copy active runtime configuration.
 * @param config Destination; NULL returns false.
 * @return true if copied.
 */
bool DCDC_PowerGetConfig(DCDC_RuntimeConfig_t *config);

/**
 * @brief Set PA7 current offset/gain calibration.
 * @param calibration Valid calibration structure.
 * @return true if accepted while idle.
 */
bool DCDC_PowerSetCurrentCalibration(
    const DCDC_AdcCalibration_t *calibration);

/** @brief Request guarded PWM start after config and calibration checks. */
bool DCDC_PowerRequestStart(void);


/** @brief Request controlled PWM stop. */
bool DCDC_PowerRequestStop(void);

/**
 * @brief Run the power state machine.
 * @param now_ms Monotonic system time in milliseconds.
 */
void DCDC_PowerProcess(uint32_t now_ms);

/** @brief Fast inline duty accessor for 10 kHz ISR PWM updates. */
uint16_t DCDC_PowerGetDutyFast(void);

/** @brief Execute the 10 kHz CC tick and schedule the 5 kHz CV tick. */
void DCDC_PowerControlTick(void);

/** @brief Copy ISR control-loop counters for commissioning diagnostics. */
void DCDC_PowerGetControlTickCounts(uint32_t *current_ticks,
                                    uint32_t *voltage_ticks);

/**
 * @brief Request a PWM-off gap for exclusive BLC/ADC1 measurement.
 * @return true if the current state can enter the gap.
 */
bool DCDC_PowerRequestMeasurementGap(void);

/** @brief Immediately force PWM, ADC and PI state to a safe fault state. */
void DCDC_PowerForceSafe(void);

/** @brief Check whether a protection recovery may return to IDLE. */
bool DCDC_PowerCheckProtectionRecovery(void);

/** @brief Clear a safe DCDC fault and return the power manager to IDLE. */
bool DCDC_PowerRecoverToIdle(void);

/**
 * @brief Copy current lifecycle status.
 * @param status Destination; NULL returns false.
 * @return true if copied.
 */
bool DCDC_PowerGetStatus(DCDC_PowerStatus_t *status);

/**
 * @brief Check whether ADC1 may be exclusively used by BLC.
 * @return true only while DCDC is idle.
 */
bool DCDC_PowerIsSafeToMeasure(void);

#endif
