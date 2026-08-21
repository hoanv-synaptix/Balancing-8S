#include "app_main.h"
#include "main.h"
#include "bms_data.h"
#include "chg_pump.h"
#include "phase_pwm.h"
#include "logger.h"
#include "adc.h"
#include "blc_service.h"
#include "blc_control.h"
#include "blc_uart_control.h"
#include "dcdc_power.h"
#include "dcdc_config.h"
#include "board_ntc.h"
#include "dwin.h"
#include "relay.h"
#include "usart.h"
#include "stm32_ota_client.h"

#ifndef BLC_SYSTEM_TEST_ENABLED
#define BLC_SYSTEM_TEST_ENABLED 0
#endif

#ifndef BLC_CONTROL_ENABLED
#define BLC_CONTROL_ENABLED 1
#endif

volatile bms_data_t g_bms = {0};
volatile uint32_t g_tick_10ms = 0;
volatile uint32_t g_tick_100ms = 0;
volatile uint32_t g_tick_1s = 0;

void app_safe_early_init(void)
{
    /* This runs after GPIO clocks/levels are initialized and before TIM1 or
     * any power-stage peripheral can be started. */
    phase_pwm_force_safe();
}

#define HW_TEST_PWM_FREQ_HZ   DCDC_PWM_FREQUENCY_HZ
#define HW_TEST_PWM_DEADTIME  100U
#define HW_TEST_STARTUP_DUTY  DCDC_DUTY_MIN_PERMILLE / 10U
#define HW_TEST_MUX_Y         0U
#define HW_TEST_ADC_RAW_MIN   0U
#define HW_TEST_ADC_RAW_MAX   260U
#define HW_TEST_MAX_DUTY      DCDC_DUTY_MAX_PERMILLE / 10U
#define HW_TEST_ADC_PERIOD_MS 2U
#define HW_TEST_LOG_PERIOD_MS 500U

#if !BLC_CONTROL_ENABLED
static uint8_t s_phase_pwm_duty;
static uint16_t s_pot_raw;
static uint32_t s_last_adc_start_ms;
static uint32_t s_last_log_ms;
static uint32_t s_adc_error_count;
static bool s_adc_enabled;
#endif

#if BLC_SYSTEM_TEST_ENABLED
typedef enum
{
    BLC_SYS_TEST_WAIT_START = 0,
    BLC_SYS_TEST_RUNNING,
    BLC_SYS_TEST_WAIT_IDLE
} blc_system_test_state_t;

#define BLC_SYS_TEST_START_DELAY_MS  1000u
#define BLC_SYS_TEST_RUN_TIME_MS     2000u

static blc_system_test_state_t s_blc_system_test_state;
static uint8_t s_blc_system_test_cell;
static uint32_t s_blc_system_test_state_ms;

static void blc_system_test_process(uint32_t now_ms)
{
    const BLC_HandleTypeDef *blc = BLC_Service_GetHandle();

    if (blc == NULL) {
        return;
    }

    switch (s_blc_system_test_state) {
    case BLC_SYS_TEST_WAIT_START:
        if (BLC_IsIdle(blc) &&
            ((uint32_t)(now_ms - s_blc_system_test_state_ms) >=
             BLC_SYS_TEST_START_DELAY_MS)) {
            if (BLC_Service_StartCell(s_blc_system_test_cell) == BLC_OK) {
                LOGI("BLC_TEST", "start cell=%u\r\n",
                     (unsigned)s_blc_system_test_cell);
                s_blc_system_test_state = BLC_SYS_TEST_RUNNING;
                s_blc_system_test_state_ms = now_ms;
            } else {
                LOGE("BLC_TEST", "start cell=%u failed\r\n",
                     (unsigned)s_blc_system_test_cell);
                s_blc_system_test_state_ms = now_ms;
            }
        }
        break;

    case BLC_SYS_TEST_RUNNING:
        if (BLC_IsBalancing(blc) &&
            ((uint32_t)(now_ms - s_blc_system_test_state_ms) >=
             BLC_SYS_TEST_RUN_TIME_MS)) {
            if (BLC_Service_Stop() == BLC_OK) {
                LOGI("BLC_TEST", "stop cell=%u\r\n",
                     (unsigned)s_blc_system_test_cell);
                s_blc_system_test_state = BLC_SYS_TEST_WAIT_IDLE;
                s_blc_system_test_state_ms = now_ms;
            } else {
                BLC_Service_ForceSafeState();
                LOGE("BLC_TEST", "stop cell=%u failed\r\n",
                     (unsigned)s_blc_system_test_cell);
                s_blc_system_test_state = BLC_SYS_TEST_WAIT_START;
                s_blc_system_test_state_ms = now_ms;
            }
        }
        break;

    case BLC_SYS_TEST_WAIT_IDLE:
        if (BLC_IsIdle(blc)) {
            s_blc_system_test_cell++;
            if (s_blc_system_test_cell > 8u) {
                s_blc_system_test_cell = 1u;
            }
            s_blc_system_test_state = BLC_SYS_TEST_WAIT_START;
            s_blc_system_test_state_ms = now_ms;
        }
        break;

    default:
        BLC_Service_ForceSafeState();
        s_blc_system_test_cell = 1u;
        s_blc_system_test_state = BLC_SYS_TEST_WAIT_START;
        s_blc_system_test_state_ms = now_ms;
        break;
    }
}
#endif

#if !BLC_CONTROL_ENABLED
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
#endif

void app_main_init(void)
{
    if (!logger_init()) {
        Error_Handler();
    }
    LOGI("APP", "logger ready\r\n");
    Relay_Init();
    LOGI("RELAY", "init disconnected\r\n");
    /* HMI_PWR is active-high.  Power the DWIN/RS485 side before its first
     * frame and allow the display supply to settle. */
    HAL_GPIO_WritePin(HMI_PWR_GPIO_Port, HMI_PWR_Pin, GPIO_PIN_SET);
    HAL_Delay(1500U);
    LOGI("DWIN", "HMI power enabled\r\n");
    usart1_init();
    usart2_init();
    DWIN_Init();
    
    // OTA Client uses USART1
    extern UART_HandleTypeDef huart1;
    STM32_OTA_Client_Init(&huart1);

    /* Initialize/calibrate ADCs and capture VREFINT before DCDC owns the
     * ADC1 trigger path.  Without this call adc_get_vdd_uv() remains at the
     * nominal fallback and the VREFINT diagnostic remains zero. */
    adc_init();
    LOGI("APP", "adc initialized vdda=%lumV vrefint_raw=%lu\r\n",
         (unsigned long)(adc_get_vdd_uv() / 1000UL),
         (unsigned long)adc_get_vrefint_raw());

#if BLC_CONTROL_ENABLED
    /* ADC1_IN8 is owned by the BLC cell scan. The old NTC HW-test mux must
     * not reconfigure ADC1 while a cell route is selected. */
#else
    s_adc_enabled = adc_ntc_mux_init();
    if (!s_adc_enabled) {
        LOGW("ADC", "NTC mux init failed, using startup duty\r\n");
    }
#endif

    if (chg_pump_init() != PWM_OK) {
        LOGE("CHG_PUMP", "init failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "charge pump initialized\r\n");
    if (chg_pump_configure(200000U, 50U) != PWM_OK) {
        LOGE("CHG_PUMP", "configure failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "charge pump configured\r\n");
    if (chg_pump_start() != PWM_OK) {
        LOGE("CHG_PUMP", "start failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "charge pump started\r\n");

    if (phase_pwm_init() != PWM_OK) {
        LOGE("PHASE_PWM", "init failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "phase pwm initialized\r\n");
    if (phase_pwm_configure(HW_TEST_PWM_FREQ_HZ, HW_TEST_STARTUP_DUTY,
                            HW_TEST_PWM_DEADTIME) != PWM_OK) {
        LOGE("PHASE_PWM", "configure failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "phase pwm configured\r\n");
    if (!DCDC_PowerInit()) {
        LOGE("DCDC", "power manager init failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "dcdc power manager initialized\r\n");
    board_ntc_init();
    if (BLC_Service_Init() != BLC_OK) {
        LOGE("BLC", "HC595/route init failed\r\n");
        Error_Handler();
    }
    LOGI("APP", "blc service initialized\r\n");

#if BLC_SYSTEM_TEST_ENABLED
    s_blc_system_test_cell = 1u;
    s_blc_system_test_state = BLC_SYS_TEST_WAIT_START;
    s_blc_system_test_state_ms = HAL_GetTick();
#endif

#if BLC_CONTROL_ENABLED
    BLC_Control_Init();
    LOGI("APP", "blc control started\r\n");
#endif

#if !BLC_CONTROL_ENABLED
    s_phase_pwm_duty = HW_TEST_STARTUP_DUTY;
    s_last_adc_start_ms = HAL_GetTick();
    LOGI("HWTEST", "adc Y%u -> pwm=%uHz duty=0..%u%% raw=0..%u\r\n",
         (unsigned)HW_TEST_MUX_Y,
         (unsigned)HW_TEST_PWM_FREQ_HZ,
         (unsigned)HW_TEST_MAX_DUTY,
         (unsigned)HW_TEST_ADC_RAW_MAX);
#endif
}

void app_main_loop(void)
{
    const uint32_t now_ms = HAL_GetTick();
    
    STM32_OTA_Client_Poll();
    BLC_Service_Process(now_ms);
#ifndef DISABLE_LOGS
    BLC_UartControl_Process();
#endif
#if BLC_CONTROL_ENABLED
    BLC_Control_Process(now_ms);
#endif
    board_ntc_process(now_ms);
    DCDC_PowerProcess(now_ms);
    DWIN_Process(now_ms);
#if BLC_SYSTEM_TEST_ENABLED
    blc_system_test_process(now_ms);
#endif
#if !BLC_CONTROL_ENABLED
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
#endif

    bms_iwdg_refresh();
}
