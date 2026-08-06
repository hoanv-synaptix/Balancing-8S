#ifndef DCDC_VOLTAGE_H
#define DCDC_VOLTAGE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
    uint16_t raw;
    uint32_t voltage_mv;
    uint32_t sequence;
    uint32_t timestamp_us;
    bool valid;
} DCDC_VoltageSample_t;

/* DCDC voltage monitor — hardware-triggered ADC1 via TIM3 TRGO.
 *
 * DCDC feedback sampling is synchronized at 80 kHz (12.5 μs period).
 *
 * Architecture:
 *   TIM3 Update event → ADC1/ADC2 regular-simultaneous trigger
 *   ADC1 IN6 (PA6) + ADC2 IN7 (PA7) sampled together at 80 kHz
 *   DMA1 Channel1 in CIRCULAR mode → packed ADC1/ADC2 sample
 *   DMA transfer-complete ISR → publish synchronized U/I pair
 *
 * The cell voltage scan (adc_scan_8cells) temporarily stops the DMA,
 * performs blocking single-channel reads, then resumes.
 */

/* Init: configure TIM3 TRGO, circular DMA, start monitoring. */
void dcdc_voltage_init(void);

/* Stop monitoring (used during cell scan / OTA flash etc.). */
void dcdc_voltage_stop(void);

/* Resume monitoring after stop. */
void dcdc_voltage_start(void);
bool dcdc_voltage_get_sample(DCDC_VoltageSample_t *sample);
uint16_t dcdc_voltage_get_raw_fast(void);

#endif // DCDC_VOLTAGE_H
