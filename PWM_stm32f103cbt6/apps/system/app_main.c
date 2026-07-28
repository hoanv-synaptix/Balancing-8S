#include "app_main.h"
#include "main.h"
#include "bms_data.h"
#include "chg_pump.h"
#include "phase_pwm.h"
#include "logger.h"
#include "adc.h"

volatile bms_data_t g_bms = {0};
volatile uint32_t g_tick_10ms = 0;
volatile uint32_t g_tick_100ms = 0;
volatile uint32_t g_tick_1s = 0;

#define HW_TEST_PWM_FREQ_HZ   160000U
#define HW_TEST_PWM_DEADTIME  100U
#define HW_TEST_STARTUP_DUTY  2U
#define HW_TEST_MUX_Y         0U
#define HW_TEST_ADC_RAW_MIN   0U
#define HW_TEST_ADC_RAW_MAX   260U
#define HW_TEST_MAX_DUTY      45U
#define HW_TEST_ADC_PERIOD_MS 2U
#define HW_TEST_LOG_PERIOD_MS 500U

static uint8_t s_phase_pwm_duty;
static uint16_t s_pot_raw;
static uint32_t s_last_adc_start_ms;
static uint32_t s_last_log_ms;
static uint32_t s_adc_error_count;
static bool s_adc_enabled;

static uint8_t hw_test_map_adc_to_duty(uint16_t raw) {
    if (raw <= HW_TEST_ADC_RAW_MIN) {
        return 0u;
    }
    if (raw >= HW_TEST_ADC_RAW_MAX) {
        return HW_TEST_MAX_DUTY;
    }

    const uint32_t span = HW_TEST_ADC_RAW_MAX - HW_TEST_ADC_RAW_MIN;
    const uint32_t offset = raw - HW_TEST_ADC_RAW_MIN;
    return (uint8_t)((offset * HW_TEST_MAX_DUTY + (span / 2u)) / span);
}

void app_main_init(void)
{
    if (!logger_init()) {
        Error_Handler();
    }
    LOGI("APP", "logger ready\r\n");

    s_adc_enabled = adc_ntc_mux_init();
    if (!s_adc_enabled) {
        LOGW("ADC", "NTC mux init failed, using startup duty\r\n");
    }

    if (chg_pump_init() != PWM_OK) {
        LOGE("CHG_PUMP", "init failed\r\n");
        Error_Handler();
    }
    if (chg_pump_configure(200000U, 50U) != PWM_OK) {
        LOGE("CHG_PUMP", "configure failed\r\n");
        Error_Handler();
    }
    if (chg_pump_start() != PWM_OK) {
        LOGE("CHG_PUMP", "start failed\r\n");
        Error_Handler();
    }

    if (phase_pwm_init() != PWM_OK) {
        LOGE("PHASE_PWM", "init failed\r\n");
        Error_Handler();
    }
    if (phase_pwm_configure(HW_TEST_PWM_FREQ_HZ, HW_TEST_STARTUP_DUTY,
                            HW_TEST_PWM_DEADTIME) != PWM_OK) {
        LOGE("PHASE_PWM", "configure failed\r\n");
        Error_Handler();
    }
    if (phase_pwm_start() != PWM_OK) {
        LOGE("PHASE_PWM", "start failed\r\n");
        Error_Handler();
    }

    s_phase_pwm_duty = HW_TEST_STARTUP_DUTY;
    s_last_adc_start_ms = HAL_GetTick();
    LOGI("HWTEST", "adc Y%u -> pwm=%uHz duty=0..%u%% raw=0..%u\r\n",
         (unsigned)HW_TEST_MUX_Y,
         (unsigned)HW_TEST_PWM_FREQ_HZ,
         (unsigned)HW_TEST_MAX_DUTY,
         (unsigned)HW_TEST_ADC_RAW_MAX);
}

void app_main_loop(void)
{
    const uint32_t now_ms = HAL_GetTick();
    uint16_t raw_filtered = 0u;
    const adc_ntc_mux_status_t adc_status = s_adc_enabled
        ? adc_ntc_mux_process(&raw_filtered)
        : ADC_NTC_MUX_IDLE;

    if (adc_status == ADC_NTC_MUX_READY) {
        s_pot_raw = raw_filtered;
        const uint8_t duty = hw_test_map_adc_to_duty(raw_filtered);
        if (duty != s_phase_pwm_duty) {
            if (phase_pwm_set_duty(duty) == PWM_OK) {
                s_phase_pwm_duty = duty;
            }
        }
    } else if (adc_status == ADC_NTC_MUX_ERROR) {
        s_adc_error_count++;
    }

    if (s_adc_enabled && !adc_ntc_mux_is_busy() &&
        ((uint32_t)(now_ms - s_last_adc_start_ms) >= HW_TEST_ADC_PERIOD_MS)) {
        if (adc_ntc_mux_start(HW_TEST_MUX_Y)) {
            s_last_adc_start_ms = now_ms;
        }
    }

    if ((uint32_t)(now_ms - s_last_log_ms) >= HW_TEST_LOG_PERIOD_MS) {
        LOGI("HWTEST", "pot raw=%u duty=%u%% adc_err=%lu\r\n",
             (unsigned)s_pot_raw,
             (unsigned)s_phase_pwm_duty,
             (unsigned long)s_adc_error_count);
        s_last_log_ms = now_ms;
    }

    bms_iwdg_refresh();
}
