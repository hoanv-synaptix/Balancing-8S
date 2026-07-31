#include "blc_test.h"
#include "blc_hc595_adapter.h"

#define BLC_TEST_DELAY_MS 700u

#if BLC_FACTORY_TEST_ENABLED

void BLC_Test_Init(BLC_TestContext_t *test, BLC_HandleTypeDef *blc, BLC_TestMode_t mode)
{
    if (test == NULL || blc == NULL) return;
    test->blc = blc;
    test->mode = mode;
    test->state_started_ms = 0;
    test->current_step = 0;
}

void BLC_Test_Process(BLC_TestContext_t *test, uint32_t now_ms)
{
    if (test == NULL || test->blc == NULL) return;

    if (test->mode == BLC_TEST_MODE_WALKING_BIT) {
        if (!BLC_IsIdle(test->blc)) {
            return;
        }

        if (now_ms - test->state_started_ms >= BLC_TEST_DELAY_MS) {
            test->state_started_ms = now_ms;
            if (test->current_step < 16) {
                uint16_t logical_val = (uint16_t)(1u << test->current_step);
                BLC_HC595_WriteLogical16(test->blc->driver, logical_val);
                test->current_step++;
            } else {
                BLC_HC595_WriteLogical16(test->blc->driver, 0x0000);
                test->current_step = 0; // loop
            }
        }
    } else if (test->mode == BLC_TEST_MODE_SEQUENCER) {
        if (BLC_IsIdle(test->blc)) {
            if (now_ms - test->state_started_ms >= 1000u) {
                test->current_step++;
                if (test->current_step < 1 || test->current_step > 8) {
                    test->current_step = 1;
                }
                BLC_Start(test->blc, test->current_step);
                test->state_started_ms = now_ms;
            }
        } else if (BLC_IsBalancing(test->blc)) {
            if (now_ms - test->state_started_ms >= 2000u) {
                BLC_RequestStop(test->blc);
                test->state_started_ms = now_ms; // Wait to hit idle
            }
        } else {
            // FSM is in transition, just update the timer for when it hits idle or balancing
            test->state_started_ms = now_ms;
        }
    }
}

#else

void BLC_Test_Init(BLC_TestContext_t *test, BLC_HandleTypeDef *blc, BLC_TestMode_t mode)
{
    (void)test;
    (void)blc;
    (void)mode;
}

void BLC_Test_Process(BLC_TestContext_t *test, uint32_t now_ms)
{
    (void)test;
    (void)now_ms;
}

#endif
