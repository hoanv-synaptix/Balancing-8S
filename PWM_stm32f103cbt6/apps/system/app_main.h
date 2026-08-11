#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdint.h>
#include "stm32f1xx_hal.h"
#include "stm32f103xb.h"

#define IWDG_REFRESH_KEY  0xAAAAU

void app_main_init(void);
void app_main_loop(void);
void app_safe_early_init(void);

static inline void bms_iwdg_refresh(void) {
    IWDG->KR = IWDG_REFRESH_KEY;
}

#endif /* APP_MAIN_H */
