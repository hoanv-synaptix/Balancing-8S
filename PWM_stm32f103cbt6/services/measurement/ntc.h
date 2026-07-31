#ifndef NTC_H
#define NTC_H

#include <stdint.h>

/* NTC calculation using Steinhart-Hart equation
 *
 * External NTCs (on battery):
 *   Part: NTCG163JF103FT1S (Murata)
 *   R25 = 10kΩ, Beta = 4050
 *   Vdd = 3.3V, Pull-up = 10kΩ in voltage divider
 *
 * Onboard NTC:
 *   Same part NTCG163JF103FT1S
 *   R25 = 10kΩ, Beta = 4050
 *   Pull-up = 10kΩ in voltage divider
 */

#define NTC_R25       10000   // Ω at 25°C
#define NTC_BETA      4050    // Beta coefficient
#define NTC_R_PULLUP  10000   // Ω pull-up resistor
#define NTC_VDD_MV    3300    // mV
#define NTC_ADC_MAX   4095    // 12-bit ADC

/* Boundary / guard values — all temperatures in °C × 10 */
#define NTC_MAX_TEMP_X10     1250    // 125.0°C — open circuit or very hot guard
#define NTC_MIN_TEMP_X10     -400    // -40.0°C — short circuit or very cold guard
#define NTC_MAX_ADC_DELTA    10      // Guard band near ADC max (open circuit)
#define NTC_MIN_ADC_VALUE    10      // Guard band near ADC min (short circuit)

/* Convert raw ADC value (0-4095) to temperature in °C × 10.
 * Returns temperature × 10, e.g. 255 = 25.5°C */
int16_t ntc_adc_to_temp(uint16_t adc_value);

#endif // NTC_H
