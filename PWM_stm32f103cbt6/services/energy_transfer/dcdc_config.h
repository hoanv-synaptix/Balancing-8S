#ifndef DCDC_CONFIG_H
#define DCDC_CONFIG_H

#include <stdint.h>

/* Engineering constants are centralized here.  Runtime code must use these
 * names instead of embedding hardware values in control logic. */
#define DCDC_PWM_FREQUENCY_HZ             160000UL
#define DCDC_DUTY_MIN_PERMILLE            0U
#define DCDC_DUTY_MAX_PERMILLE            400U

/* Canonical closed-loop timing. TIM1 is center aligned, therefore it has two
 * counter end-points per PWM period. The repetition counter divides those
 * end-points down to one 10 kHz control/update event. */
#define DCDC_ADC_SAMPLE_FREQUENCY_HZ      10000UL
#define DCDC_CONTROL_LOOP_FREQUENCY_HZ    DCDC_ADC_SAMPLE_FREQUENCY_HZ
#define DCDC_CONTROL_LOOP_PERIOD_NS       100000UL
#define DCDC_CONTROL_LOOP_PERIOD_US       100UL
#define DCDC_VOLTAGE_LOOP_FREQUENCY_HZ    5000UL
#define DCDC_VOLTAGE_TICK_DIVIDER         2U
#define DCDC_VOLTAGE_LOOP_PERIOD_US       200UL
#define DCDC_TIM1_REPETITION_COUNTER      31U
/* Sample halfway between consecutive TIM1 counter end-points. */
#define DCDC_ADC_SAMPLE_PHASE_PERMILLE    500U

#if ((DCDC_PWM_FREQUENCY_HZ % DCDC_ADC_SAMPLE_FREQUENCY_HZ) != 0U)
#error "DCDC PWM frequency must be an integer multiple of ADC frequency"
#endif
#if ((DCDC_ADC_SAMPLE_FREQUENCY_HZ % DCDC_VOLTAGE_LOOP_FREQUENCY_HZ) != 0U)
#error "DCDC ADC frequency must be an integer multiple of CV frequency"
#endif
#if (DCDC_VOLTAGE_TICK_DIVIDER != \
     (DCDC_ADC_SAMPLE_FREQUENCY_HZ / DCDC_VOLTAGE_LOOP_FREQUENCY_HZ))
#error "DCDC CV divider does not match configured loop frequencies"
#endif
#if (DCDC_TIM1_REPETITION_COUNTER != \
     ((2U * DCDC_PWM_FREQUENCY_HZ / DCDC_ADC_SAMPLE_FREQUENCY_HZ) - 1U))
#error "DCDC TIM1 repetition counter does not produce the ADC frequency"
#endif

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
#define DCDC_OVERSAMPLING_RATIO          1U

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
#define DCDC_TRANSFER_CURRENT_SIGN       1L

#define DCDC_ADC_STALE_TIMEOUT_US        20000UL
#define DCDC_SUPERVISOR_PERIOD_MS        1UL
#define DCDC_CURRENT_ADC_TIMEOUT_MS      1U
#define DCDC_VOLTAGE_DMA_SAMPLE_COUNT    1U

#define DCDC_SOFT_START_TIME_MS          100UL
#define DCDC_SOFT_STOP_TIME_MS           100UL
#define DCDC_STOP_TIMEOUT_MS             150UL
#define DCDC_STARTUP_TIMEOUT_MS          150UL
#define DCDC_MAX_BURST_TIME_MS           5000UL

#define DCDC_BLC_ROUTE_STEP_INTERVAL_MS  100UL
#define DCDC_BLC_ADC_SETTLE_TIME_MS      10UL
#define DCDC_BLC_AVERAGE_SAMPLE_COUNT    8U
#define DCDC_BLC_CELL_COUNT              8U

/* Cell sense transfer: Vadc = Vcell * 0.0866. */
#define DCDC_CELL_SENSE_GAIN_NUM         866U
#define DCDC_CELL_SENSE_GAIN_DEN         10000U
#define DCDC_BLC_CELL_RAW_MIN            0U
#define DCDC_BLC_CELL_RAW_MAX            4094U
#define DCDC_BLC_EMPTY_PACK_MAX_RAW      100U
#define DCDC_BLC_DELTA_THRESHOLD_RAW     62U
#define DCDC_BLC_LEGACY_DIRECT_PWM_ENABLED 0U

/* Gain scale used by the integer PI controller. */
#define DCDC_PI_GAIN_SCALE               1000L
#define DCDC_PI_TIME_SCALE_US            1000000L
#define DCDC_PI_GAIN_MAX                 10000000L
#define DCDC_OVP_DEBOUNCE_SAMPLES        2U
#define DCDC_CURRENT_CAL_GAIN_MAX        100000L
#define DCDC_PROTECTION_RECOVERY_DELAY_MS       3000UL
#define DCDC_RECOVERY_COOLDOWN_MS               DCDC_PROTECTION_RECOVERY_DELAY_MS
#define DCDC_PROTECTION_MAX_CONSECUTIVE_TRIPS   3U
#define DCDC_PROTECTION_STABLE_RESET_MS         5000UL
#define DCDC_OVP_RECOVERY_THRESHOLD_PERMILLE    950U
#define DCDC_OCP_RECOVERY_THRESHOLD_PERMILLE    950U

/* Hardware-tuned commissioning defaults for the 10 kHz CC / 5 kHz CV
 * cascade. Firmware uses mV/mA and permille output with
 * DCDC_PI_GAIN_SCALE=1000. */
#define DCDC_DEFAULT_VOLTAGE_SETPOINT_MV  15000L
#define DCDC_DEFAULT_CURRENT_SETPOINT_MA  0L
#define DCDC_DEFAULT_CURRENT_MAX_MA       2000L
#define DCDC_DEFAULT_OVERVOLTAGE_LIMIT_MV 18000L
#define DCDC_DEFAULT_OVERCURRENT_LIMIT_MA 3000L
#define DCDC_DEFAULT_CURRENT_KP          250L
#define DCDC_DEFAULT_CURRENT_KI          200L
#define DCDC_DEFAULT_VOLTAGE_KP          350L
#define DCDC_DEFAULT_VOLTAGE_KI          80000L

#define DCDC_CHARGE_CAPTURE_FLAG_DECAY_TIMEOUT   (1UL << 0)
#define DCDC_CHARGE_CAPTURE_FLAG_REVERSE_CURRENT (1UL << 1)
#define DCDC_CHARGE_CAPTURE_FLAG_INVALID_SAMPLE  (1UL << 2)
#define DCDC_V4_DECAY_ZERO_CURRENT_MA            50L
#define DCDC_V4_DECAY_ZERO_SAMPLES               3U
#define DCDC_V4_DECAY_TIMEOUT_MS                 10UL

typedef struct
{
    uint32_t vdda_uv;
    uint16_t vrefint_raw;
    int32_t current_offset_raw;
    /* Optional correction multiplier; the physical PA7 gain is defined above. */
    int32_t current_gain_num;
    int32_t current_gain_den;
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

/** @brief Build the Q16 raw-to-mA scale used by the fast CC/OCP path. */
int32_t DCDC_CalculatePa7MaPerRawQ16(
    uint32_t vdda_uv, const DCDC_AdcCalibration_t *calibration);

/**
 * @brief Convert the selected PB0 BLC measurement to cell voltage.
 * @param raw          PB0 ADC count.
 * @param vdda_uv      Calibrated ADC supply/reference in microvolts.
 * @return Cell voltage in millivolts; zero for invalid inputs.
 */
uint32_t DCDC_ConvertCellToMv(uint16_t raw,
                              uint32_t vdda_uv);

#endif
