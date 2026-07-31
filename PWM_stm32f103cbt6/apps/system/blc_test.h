#ifndef BLC_TEST_H
#define BLC_TEST_H

#include "blc_route.h"
#include <stdint.h>

#ifndef BLC_FACTORY_TEST_ENABLED
#define BLC_FACTORY_TEST_ENABLED 0
#endif

typedef enum {
    BLC_TEST_MODE_WALKING_BIT,
    BLC_TEST_MODE_SEQUENCER
} BLC_TestMode_t;

typedef struct {
    BLC_HandleTypeDef *blc;
    BLC_TestMode_t mode;
    uint32_t state_started_ms;
    uint8_t current_step;
} BLC_TestContext_t;

void BLC_Test_Init(BLC_TestContext_t *test, BLC_HandleTypeDef *blc, BLC_TestMode_t mode);
void BLC_Test_Process(BLC_TestContext_t *test, uint32_t now_ms);

#endif /* BLC_TEST_H */
