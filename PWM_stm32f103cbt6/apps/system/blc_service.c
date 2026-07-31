#include "blc_service.h"
#include "main.h"
#include "blc_test.h"
#include "phase_pwm.h"
#include <stdbool.h>

extern SPI_HandleTypeDef hspi1;

static HC595_HandleTypeDef s_hc595_driver = {
    .hspi = &hspi1,
    .latch_port = HC595_SP1_NSS_GPIO_Port,
    .latch_pin = HC595_SP1_NSS_Pin,
    .noe_port = HC595_nOE_GPIO_Port,
    .noe_pin = HC595_nOE_Pin,
    .nmr_port = HC595_nMR_GPIO_Port,
    .nmr_pin = HC595_nMR_Pin,
    .active_low = true,
    .swap_bytes = true,
    .logical_to_physical_map = NULL,
    .last_hal_status = HAL_OK
};

static BLC_HC595_HandleTypeDef s_hc595 = {
    .driver = &s_hc595_driver
};

static BLC_HandleTypeDef s_blc;
static BLC_TestContext_t s_test;
static bool s_phase_pwm_active;

BLC_Result_t BLC_Service_Init(void)
{
    if (BLC_HC595_Init(&s_hc595) != HAL_OK) {
        BLC_HC595_ForceSafe(&s_hc595);
        return BLC_DRIVER_ERROR;
    }

    BLC_Result_t res = BLC_Init(&s_blc, &s_hc595, 10u);
    if (res == BLC_OK) {
#if BLC_FACTORY_TEST_ENABLED
        BLC_Test_Init(&s_test, &s_blc, BLC_TEST_MODE_WALKING_BIT);
#endif
        s_phase_pwm_active = false;
    }
    return res;
}

void BLC_Service_Process(uint32_t now_ms)
{
    BLC_Process(&s_blc, now_ms);

    if (s_phase_pwm_active && !BLC_IsBalancing(&s_blc)) {
        (void)phase_pwm_stop();
        s_phase_pwm_active = false;
    }

    if (BLC_IsReadyForPwm(&s_blc) && !s_phase_pwm_active) {
        if (phase_pwm_start() == PWM_OK) {
            s_phase_pwm_active = true;
        } else {
            BLC_ForceSafeState(&s_blc);
        }
    }

#if BLC_FACTORY_TEST_ENABLED
    BLC_Test_Process(&s_test, now_ms);
#else
    (void)s_test;
#endif
}

BLC_Result_t BLC_Service_StartCell(uint8_t target_cell)
{
    return BLC_Start(&s_blc, target_cell);
}

BLC_Result_t BLC_Service_SelectCellForMeasurement(uint8_t target_cell)
{
    return BLC_SelectCellForMeasurement(&s_blc, target_cell);
}

BLC_Result_t BLC_Service_ClearMeasurementRoute(void)
{
    return BLC_ClearMeasurementRoute(&s_blc);
}

BLC_Result_t BLC_Service_Stop(void)
{
    BLC_Result_t result = BLC_RequestStop(&s_blc);
    if (result != BLC_OK) {
        return result;
    }

    if (s_phase_pwm_active) {
        if (phase_pwm_stop() != PWM_OK) {
            BLC_ForceSafeState(&s_blc);
            return BLC_DRIVER_ERROR;
        }
        s_phase_pwm_active = false;
    }

    result = BLC_ConfirmPwmOff(&s_blc);
    if (result != BLC_OK) {
        return result;
    }

    return BLC_BeginTeardown(&s_blc);
}

void BLC_Service_ForceSafeState(void)
{
    if (s_phase_pwm_active) {
        (void)phase_pwm_stop();
        s_phase_pwm_active = false;
    }
    BLC_ForceSafeState(&s_blc);
}

const BLC_HandleTypeDef *BLC_Service_GetHandle(void)
{
    return &s_blc;
}
