#include "main.h"
#include "stm32f103xb.h"

/* IWDG independent watchdog — ~26s timeout @ 40kHz LSI.
 * Timeout (ms) = 1000 / (40000 / prescaler / reload)
 * We use prescaler=256 (IWDG_KR_PR_256), reload=0xFFF → ~26s */

/* CMSIS register access — no HAL IWDG driver available in this build */
void MX_IWDG_Init(void) {
    /* Enable write access to PR and RLR */
    IWDG->KR = 0x5555;
    /* Set prescaler: 0b110 = /256 */
    IWDG->PR = 0x6;
    /* Set reload value: 0xFFF */
    IWDG->RLR = 0xFFF;
    /* Start watchdog by refreshing (or just set KR = 0xCCCC, but RLR write already starts it) */
    IWDG->KR = 0xAAAA;
}
