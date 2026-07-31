#include "ntc.h"
#include <math.h>

/* Steinhart-Hart equation:
 *   1/T = 1/T0 + (1/B) * ln(R/R0)
 *   T = 1 / (1/T0 + (1/B)*ln(R/R0))
 *
 * For NTC voltage divider (pull-up to VDD):
 *   R_NTC = R_pullup * (ADC / (Vdd/ADC_max - ADC))
 *   R_NTC = R_pullup * ADC / (ADC_max - ADC)
 */

int16_t ntc_adc_to_temp(uint16_t adc_value) {
    if (adc_value >= NTC_ADC_MAX - NTC_MAX_ADC_DELTA) {
        /* Near VDD — likely open circuit or very hot */
        return NTC_MAX_TEMP_X10;
    }
    if (adc_value < NTC_MIN_ADC_VALUE) {
        /* Near 0 — likely short circuit or very cold */
        return NTC_MIN_TEMP_X10;
    }

    /* Calculate NTC resistance from ADC value */
    /* Vout = ADC * VDD / 4095
     * R_NTC = R_pullup * Vout / (VDD - Vout)
     *       = R_pullup * ADC / (ADC_max - ADC)
     */
    float r_ntc = (float)NTC_R_PULLUP * (float)adc_value
                  / ((float)NTC_ADC_MAX - (float)adc_value);

    /* Steinhart-Hart: T in Kelvin */
    float t0_k = 273.15f + 25.0f;  /* 298.15K */
    float beta_inv = 1.0f / (float)NTC_BETA;
    float ln_r = logf(r_ntc / (float)NTC_R25);
    float t_k = 1.0f / (1.0f / t0_k + beta_inv * ln_r);

    /* Convert to °C × 10 */
    float t_c = t_k - 273.15f;
    return (int16_t)(t_c * 10.0f + 0.5f);
}
