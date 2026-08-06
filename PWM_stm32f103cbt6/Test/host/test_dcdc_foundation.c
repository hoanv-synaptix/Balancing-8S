#include <assert.h>
#include <stdint.h>

#include "dcdc_config.h"
#include "pi_controller.h"
#include "phase_pwm_calc.h"

static void test_config_and_conversion(void)
{
    DCDC_RuntimeConfig_t config;
    DCDC_AdcCalibration_t calibration = {
        .vdda_uv = 3300000UL,
        .vrefint_raw = 1489U,
        .current_offset_raw = 100,
        .current_gain_num = 1,
        .current_gain_den = 1,
        .cell_gain_num = 1U,
        .cell_gain_den = 1U,
        .valid = 1U
    };

    DCDC_ConfigReset(&config);
    assert(DCDC_ConfigValidate(&config) != 0U);
    assert(config.duty_max_permille == DCDC_DUTY_MAX_PERMILLE);
    assert(DCDC_ConfigValidate(&(DCDC_RuntimeConfig_t){
        .duty_max_permille = DCDC_DUTY_MAX_PERMILLE + 1U,
        .soft_start_time_ms = 1U,
        .soft_stop_time_ms = 1U
    }) == 0U);

    assert(DCDC_ConvertVrefToVddaUv(1500U) == 3276000UL);
    assert(DCDC_ConvertPa6ToVoutMv(2048U, 3300000UL) > 25000UL);
    assert(DCDC_ConvertPa7ToCurrentMa(110U, 3300000UL, &calibration) == 25);
    assert(DCDC_ConvertCellToMv(4095U, 3300000UL, &calibration) == 3300U);
}

static void test_pi_limits(void)
{
    PI_Controller_t pi = {
        .kp = 1000,
        .ki = 0,
        .integrator_min = 0,
        .integrator_max = 450,
        .output_min = 0,
        .output_max = 450,
        .sample_period_us = 1000U
    };

    PI_Init(&pi, &pi);
    assert(PI_Update(&pi, 1000, 1000U) == 450);
    assert(pi.saturated != 0U);
    PI_Reset(&pi);
    assert(pi.integrator == 0);
}

static void test_pwm_permille(void)
{
    phase_pwm_calc_result_t result;
    assert(phase_pwm_calc_permille(72000000UL,
                                   DCDC_PWM_FREQUENCY_HZ,
                                   DCDC_DUTY_MAX_PERMILLE,
                                   100U,
                                   &result) == PWM_OK);
    assert(result.pulse_ticks > 0U);
    assert(phase_pwm_calc_permille(72000000UL,
                                   DCDC_PWM_FREQUENCY_HZ,
                                   PHASE_PWM_MAX_DUTY_PERMILLE + 1U,
                                   100U,
                                   &result) == PWM_ERR_DUTY);
}

int main(void)
{
    test_config_and_conversion();
    test_pi_limits();
    test_pwm_permille();
    return 0;
}
