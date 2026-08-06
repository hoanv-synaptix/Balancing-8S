#ifndef DCDC_CONFIG_H
#define DCDC_CONFIG_H

#include <stdint.h>

/* Engineering constants are centralized here.  Runtime code must use these
 * names instead of embedding hardware values in control logic. */
#define DCDC_PWM_FREQUENCY_HZ             160000UL
#define DCDC_DUTY_MIN_PERMILLE            0U
#define DCDC_DUTY_MAX_PERMILLE            450U

#define DCDC_ADC_RESOLUTION_COUNTS       4095UL
#define DCDC_ADC_VREFINT_NOMINAL_UV      1200000UL

/* Board-level VDDA calibration applied after VREFINT reconstruction.
 * Initial value is derived from the measured PA6 point:
 *   7998mV / 7914mV = 1.010614. */
#define DCDC_ADC_VDDA_CALIBRATION_NUM    1010614UL
#define DCDC_ADC_VDDA_CALIBRATION_DEN    1000000UL

#define DCDC_VOLTAGE_ADC_CHANNEL         6U  /* ADC1_IN6 / PA6 */
#define DCDC_CURRENT_ADC_CHANNEL         7U  /* ADC2_IN7 / PA7 */
#define DCDC_CELL_ADC_CHANNEL            8U  /* ADC1_IN8 / PB0 */
#define DCDC_ADC1_EXTSEL_TIM3_TRGO       4U  /* STM32F1 ADC EXTSEL[2:0] */
#define DCDC_ADC1_EXTSEL_TIM1_CC3        ADC_EXTERNALTRIGCONV_T1_CC3
#define DCDC_ADC_SAMPLE_FREQUENCY_HZ     10000UL
#define DCDC_OVERSAMPLING_RATIO          1U
#define DCDC_CONTROL_LOOP_FREQUENCY_HZ   20000UL
#define DCDC_CONTROL_LOOP_PERIOD_NS      50000UL
#define DCDC_CONTROL_LOOP_PERIOD_US      50UL

#define DCDC_VOLTAGE_DIVIDER_TOP_OHM     150000UL
#define DCDC_VOLTAGE_DIVIDER_BOTTOM_OHM  10000UL
#define DCDC_PA6_VOLTAGE_GAIN_NUM        (DCDC_VOLTAGE_DIVIDER_TOP_OHM + \
                                          DCDC_VOLTAGE_DIVIDER_BOTTOM_OHM)
#define DCDC_PA6_VOLTAGE_GAIN_DEN        DCDC_VOLTAGE_DIVIDER_BOTTOM_OHM

/* PA7 current path: 10 mOhm shunt followed by an amplifier gain of 31.36. */
#define DCDC_PA7_SHUNT_RESISTOR_UOHM      10000UL
#define DCDC_PA7_AMPLIFIER_GAIN_NUM      3136UL
#define DCDC_PA7_AMPLIFIER_GAIN_DEN      100UL
/* Optional production correction applied after the physical conversion. */
#define DCDC_PA7_CURRENT_CORRECTION_NUM   1L
#define DCDC_PA7_CURRENT_CORRECTION_DEN   1L

#define DCDC_CURRENT_LOOP_PERIOD_US      1000UL
#define DCDC_VOLTAGE_LOOP_PERIOD_US      1000UL
#define DCDC_VOLTAGE_TICK_DIVIDER        20U
#define DCDC_ADC_STALE_TIMEOUT_US        20000UL
#define DCDC_SUPERVISOR_PERIOD_MS        1UL
#define DCDC_CURRENT_ADC_TIMEOUT_MS      1U
#define DCDC_VOLTAGE_DMA_SAMPLE_COUNT    1U

#define DCDC_SOFT_START_TIME_MS          100UL
#define DCDC_SOFT_STOP_TIME_MS           100UL
#define DCDC_STOP_TIMEOUT_MS             150UL
#define DCDC_STARTUP_TIMEOUT_MS          150UL
#define DCDC_MAX_BURST_TIME_MS           5000UL

#define DCDC_BLC_ROUTE_STEP_INTERVAL_MS  10UL
#define DCDC_BLC_ADC_SETTLE_TIME_MS      10UL
#define DCDC_BLC_AVERAGE_SAMPLE_COUNT    8U
#define DCDC_BLC_CELL_COUNT              8U

/* Cell sense transfer: Vadc = Vcell * 0.0866. */
#define DCDC_CELL_SENSE_GAIN_NUM         866U
#define DCDC_CELL_SENSE_GAIN_DEN         10000U
#define DCDC_BLC_BALANCE_TIMEOUT_MS      5000UL
#define DCDC_BLC_CELL_RAW_MIN            0U
#define DCDC_BLC_CELL_RAW_MAX            4094U
#define DCDC_BLC_EMPTY_PACK_MAX_RAW      100U
#define DCDC_BLC_DELTA_THRESHOLD_RAW     62U
#define DCDC_BLC_LEGACY_DIRECT_PWM_ENABLED 0U

/* Gain scale used by the integer PI controller. */
#define DCDC_PI_GAIN_SCALE               1000L
#define DCDC_PI_TIME_SCALE_US            1000000L

/*
 * Initial PI values translated from Pack2Cell_Push_Pull.plecs:
 *   PLECS Kp_v=0.5, Ki_v=200, Kp_i=0.3, Ki_i=200.
 * Firmware uses mV/mA and permille output with DCDC_PI_GAIN_SCALE=1000,
 * therefore Kp_v=500 and Kp_i=300 preserve the proportional conversion.
 * These are commissioning defaults, not final hardware-tuned gains.
 */
#define DCDC_DEFAULT_CURRENT_KP          300L
#define DCDC_DEFAULT_CURRENT_KI          200L
#define DCDC_DEFAULT_VOLTAGE_KP          500L
#define DCDC_DEFAULT_VOLTAGE_KI          200L

typedef struct
{
    uint32_t vdda_uv;
    uint16_t vrefint_raw;
    int32_t current_offset_raw;
    /* Optional correction multiplier; the physical PA7 gain is defined above. */
    int32_t current_gain_num;
    int32_t current_gain_den;
    uint32_t cell_gain_num;
    uint32_t cell_gain_den;
    uint8_t valid;
} DCDC_AdcCalibration_t;

typedef struct
{
    int32_t voltage_setpoint_mv;
    int32_t current_setpoint_ma;
    int32_t current_max_ma;
    int32_t current_kp;
    int32_t current_ki;
    int32_t voltage_kp;
    int32_t voltage_ki;
    uint16_t open_loop_duty_permille;
    uint16_t duty_max_permille;
    uint32_t soft_start_time_ms;
    uint32_t soft_stop_time_ms;
    int32_t overvoltage_limit_mv;
    int32_t undervoltage_limit_mv;
    int32_t overcurrent_limit_ma;
} DCDC_RuntimeConfig_t;

extern const DCDC_RuntimeConfig_t g_dcdc_default_config;

/**
 * @brief Validate all runtime limits before they become active.
 * @param config  Candidate configuration; NULL is invalid.
 * @return 1 when ranges and setpoint relationships are valid, otherwise 0.
 */
uint8_t DCDC_ConfigValidate(const DCDC_RuntimeConfig_t *config);

/**
 * @brief Copy safe compile-time defaults to a runtime configuration.
 * @param config  Destination structure; NULL is ignored.
 */
void DCDC_ConfigReset(DCDC_RuntimeConfig_t *config);

/**
 * @brief Reconstruct VDDA from the internal VREFINT measurement.
 * @param vrefint_raw  Raw ADC count from the STM32 internal reference.
 * @return VDDA in microvolts; zero when the raw input is zero.
 */
uint32_t DCDC_ConvertVrefToVddaUv(uint16_t vrefint_raw);

/**
 * @brief Convert PA6 divider voltage to DCDC output voltage.
 * @param raw      PA6 ADC count.
 * @param vdda_uv  Calibrated ADC supply/reference in microvolts.
 * @return Vout in millivolts; zero when VDDA is invalid.
 */
uint32_t DCDC_ConvertPa6ToVoutMv(uint16_t raw, uint32_t vdda_uv);

/**
 * @brief Convert PA7 current-sense ADC count to current.
 * @param raw          PA7 ADC count.
 * @param vdda_uv     VDDA reconstructed from VREFINT, in microvolts.
 * @param calibration Optional offset/correction calibration structure.
 * @return Current in milliamperes; zero for invalid calibration.
 */
int32_t DCDC_ConvertPa7ToCurrentMa(uint16_t raw,
                                   uint32_t vdda_uv,
                                   const DCDC_AdcCalibration_t *calibration);

/**
 * @brief Convert the selected PB0 BLC measurement to cell voltage.
 * @param raw          PB0 ADC count.
 * @param vdda_uv      Calibrated ADC supply/reference in microvolts.
 * @param calibration Valid cell-sense gain calibration.
 * @return Cell voltage in millivolts; zero for invalid inputs.
 */
uint32_t DCDC_ConvertCellToMv(uint16_t raw,
                              uint32_t vdda_uv,
                              const DCDC_AdcCalibration_t *calibration);

#endif
