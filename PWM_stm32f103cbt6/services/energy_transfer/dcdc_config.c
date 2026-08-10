#include "dcdc_config.h"

#include <stddef.h>

const DCDC_RuntimeConfig_t g_dcdc_default_config = {
    .voltage_setpoint_mv = 0,
    .current_setpoint_ma = 0,
    .current_max_ma = 0,
    .current_kp = DCDC_DEFAULT_CURRENT_KP,
    .current_ki = DCDC_DEFAULT_CURRENT_KI,
    .voltage_kp = DCDC_DEFAULT_VOLTAGE_KP,
    .voltage_ki = DCDC_DEFAULT_VOLTAGE_KI,
    .open_loop_duty_permille = 0U,
    .duty_max_permille = DCDC_DUTY_MAX_PERMILLE,
    .soft_start_time_ms = DCDC_SOFT_START_TIME_MS,
    .soft_stop_time_ms = DCDC_SOFT_STOP_TIME_MS,
    .overvoltage_limit_mv = 0,
    .undervoltage_limit_mv = 0,
    .overcurrent_limit_ma = 0
};

/** @brief Validate runtime DCDC limits and setpoints before activation. */
uint8_t DCDC_ConfigValidate(const DCDC_RuntimeConfig_t *config)
{
    if (config == NULL) {
        return 0U;
    }
    if (config->duty_max_permille > DCDC_DUTY_MAX_PERMILLE ||
        config->open_loop_duty_permille > config->duty_max_permille ||
        config->voltage_setpoint_mv < 0 ||
        config->current_setpoint_ma < 0 ||
        config->current_max_ma < 0 ||
        config->current_setpoint_ma > config->current_max_ma ||
        config->current_kp < 0 ||
        config->current_kp > DCDC_PI_GAIN_MAX ||
        config->current_ki < 0 ||
        config->current_ki > DCDC_PI_GAIN_MAX ||
        config->voltage_kp < 0 ||
        config->voltage_kp > DCDC_PI_GAIN_MAX ||
        config->voltage_ki < 0 ||
        config->voltage_ki > DCDC_PI_GAIN_MAX ||
        config->overvoltage_limit_mv < 0 ||
        config->undervoltage_limit_mv < 0 ||
        config->overcurrent_limit_ma < 0 ||
        (config->overvoltage_limit_mv > 0 &&
         config->voltage_setpoint_mv >= config->overvoltage_limit_mv) ||
        (config->overcurrent_limit_ma > 0 &&
         config->current_max_ma > config->overcurrent_limit_ma) ||
        config->soft_start_time_ms == 0U ||
        config->soft_stop_time_ms == 0U) {
        return 0U;
    }
    return 1U;
}

/** @brief Restore the compile-time default DCDC configuration. */
void DCDC_ConfigReset(DCDC_RuntimeConfig_t *config)
{
    if (config != NULL) {
        *config = g_dcdc_default_config;
    }
}

/** @brief Convert VREFINT ADC counts to the measured VDDA in microvolts. */
uint32_t DCDC_ConvertVrefToVddaUv(uint16_t vrefint_raw)
{
    /* PLECS/measurement equivalent: ADC reference normalization.
     * VREFINT is used to reconstruct the real STM32 VDDA before converting
     * PA6, PA7 and PB0 raw counts to engineering units. */
    if (vrefint_raw == 0U) {
        return 0U;
    }
    return (uint32_t)(((uint64_t)DCDC_ADC_VREFINT_NOMINAL_UV *
                       DCDC_ADC_RESOLUTION_COUNTS) / vrefint_raw);
}

/** @brief Convert PA6 divider counts to DCDC output voltage in millivolts. */
uint32_t DCDC_ConvertPa6ToVoutMv(uint16_t raw, uint32_t vdda_uv)
{
    /* PLECS signal: Vout / PWR_HV+ feedback.
     * Hardware path: PWR_HV+ -> 150k/10k divider -> PA6. */
    if (vdda_uv == 0U) {
        return 0U;
    }
    const uint64_t pin_uv = ((uint64_t)vdda_uv * raw) /
                            DCDC_ADC_RESOLUTION_COUNTS;
    const uint64_t vout_uv = (pin_uv * DCDC_PA6_VOLTAGE_GAIN_NUM) /
                             DCDC_PA6_VOLTAGE_GAIN_DEN;
    return (uint32_t)(vout_uv / 1000U);
}

/** @brief Convert PA7 ADC counts to current in milliamperes. */
int32_t DCDC_ConvertPa7ToCurrentMa(uint16_t raw,
                                   uint32_t vdda_uv,
                                   const DCDC_AdcCalibration_t *calibration)
{
    /* PLECS signal: DCDC inductor/output current feedback.
     * Common ADC chain: VREFINT -> VDDA -> PA7 voltage -> current.
     * PA7 hardware path: 10 mOhm shunt and gain 31.36.
     * current_gain_num/den is only an optional correction multiplier. */
    if (vdda_uv == 0U || calibration == NULL || !calibration->valid ||
        calibration->current_gain_num <= 0 ||
        calibration->current_gain_num > DCDC_CURRENT_CAL_GAIN_MAX ||
        calibration->current_gain_den <= 0 ||
        calibration->current_gain_den > DCDC_CURRENT_CAL_GAIN_MAX) {
        return 0;
    }
    const int32_t corrected_raw = (int32_t)raw -
                                  calibration->current_offset_raw;
    if (corrected_raw <= 0) {
        return 0;
    }

    const uint64_t pa7_uv = ((uint64_t)vdda_uv *
                             (uint32_t)corrected_raw) /
                            DCDC_ADC_RESOLUTION_COUNTS;
    const uint64_t current_ma = (pa7_uv * 1000ULL *
                                  DCDC_PA7_AMPLIFIER_GAIN_DEN *
                                  (uint32_t)calibration->current_gain_num) /
                                 (DCDC_PA7_SHUNT_RESISTOR_UOHM *
                                  DCDC_PA7_AMPLIFIER_GAIN_NUM *
                                  (uint32_t)calibration->current_gain_den);
    return (int32_t)current_ma;
}

int32_t DCDC_CalculatePa7MaPerRawQ16(
    uint32_t vdda_uv, const DCDC_AdcCalibration_t *calibration)
{
    if (vdda_uv == 0U || calibration == NULL || !calibration->valid ||
        calibration->current_gain_num <= 0 ||
        calibration->current_gain_num > DCDC_CURRENT_CAL_GAIN_MAX ||
        calibration->current_gain_den <= 0 ||
        calibration->current_gain_den > DCDC_CURRENT_CAL_GAIN_MAX) {
        return 0;
    }
    const uint64_t numerator = (uint64_t)vdda_uv * 1000ULL *
                               DCDC_PA7_AMPLIFIER_GAIN_DEN *
                               (uint32_t)calibration->current_gain_num *
                               65536ULL;
    const uint64_t denominator = (uint64_t)DCDC_ADC_RESOLUTION_COUNTS *
                                 DCDC_PA7_SHUNT_RESISTOR_UOHM *
                                 DCDC_PA7_AMPLIFIER_GAIN_NUM *
                                 (uint32_t)calibration->current_gain_den;
    return (denominator == 0U) ? 0 : (int32_t)(numerator / denominator);
}

/** @brief Convert the selected BLC cell ADC result to millivolts. */
uint32_t DCDC_ConvertCellToMv(uint16_t raw,
                              uint32_t vdda_uv,
                              const DCDC_AdcCalibration_t *calibration)
{
    /* PLECS signal: selected cell voltage through the BLC measurement route.
     * This signal belongs to the BLC supervisor, not the fast DCDC PI loops. */
    if (vdda_uv == 0U || calibration == NULL || !calibration->valid ||
        calibration->cell_gain_den == 0U) {
        return 0U;
    }
    const uint64_t pin_uv = ((uint64_t)vdda_uv * raw) /
                            DCDC_ADC_RESOLUTION_COUNTS;
    return (uint32_t)((pin_uv * calibration->cell_gain_num) /
                      calibration->cell_gain_den / 1000U);
}
