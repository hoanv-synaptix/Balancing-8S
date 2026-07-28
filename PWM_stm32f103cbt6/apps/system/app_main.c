#include "app_main.h"
#include "main.h"
#include "bms_data.h"
#include "chg_pump.h"
#include "phase_pwm.h"
#include "logger.h"

volatile bms_data_t g_bms = {0};
volatile uint32_t g_tick_10ms = 0;
volatile uint32_t g_tick_100ms = 0;
volatile uint32_t g_tick_1s = 0;

#define HW_TEST_PWM_FREQ_HZ   160000U
#define HW_TEST_PWM_DUTY      2U
#define HW_TEST_PWM_DEADTIME  100U

static uint8_t s_phase_pwm_duty;

void app_main_init(void)
{
    if (!logger_init()) {
        Error_Handler();
    }
    LOGI("APP", "logger ready\r\n");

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
    if (phase_pwm_configure(HW_TEST_PWM_FREQ_HZ, HW_TEST_PWM_DUTY, HW_TEST_PWM_DEADTIME) != PWM_OK) {
        LOGE("PHASE_PWM", "configure failed\r\n");
        Error_Handler();
    }
    if (phase_pwm_start() != PWM_OK) {
        LOGE("PHASE_PWM", "start failed\r\n");
        Error_Handler();
    }

    s_phase_pwm_duty = HW_TEST_PWM_DUTY;
    LOGI("HWTEST", "fixed pwm=%uHz duty=%u%%\r\n",
         (unsigned)HW_TEST_PWM_FREQ_HZ,
         (unsigned)s_phase_pwm_duty);
}

void app_main_loop(void)
{
    bms_iwdg_refresh();
}
