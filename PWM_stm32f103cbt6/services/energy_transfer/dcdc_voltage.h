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
 * Spec: V DCDC rate = 100μs (Excel DCDC sheet)
 *
 * Architecture:
 *   TIM3 Update event → ADC1 external trigger (TIM3_TRGO)
 *   ADC1 IN6 (PA6) sampled every 100μs (72MHz / 72 / 100)
 *   DMA1 Channel1 in CIRCULAR mode → 10-sample buffer
 *   DMA transfer-complete ISR → average → g_bms.adc_dcdc_voltage
 *
 * Oversampling: 10 readings @ 100μs = 1ms effective rate.
 * DMA TC fires every 1ms — g_bms is updated continuously.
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

#endif // DCDC_VOLTAGE_H
