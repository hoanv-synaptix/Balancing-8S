/*
 * adc_avg.h — Software circular averaging for cell voltages.
 *
 * Per Excel spec:
 *   V_CELL rate = 10ms
 *   V_RC  rate = 10ms
 *
 * Architecture:
 *   - adc_avg_push_sample() called every 10ms from bms_loop.
 *     Stores one raw sample per cell into a circular buffer (10 slots).
 *   - adc_avg_compute() called every 100ms from bms_loop.
 *     Averages all 10 slots and writes to g_bms.
 */

#ifndef ADC_AVG_H
#define ADC_AVG_H

#include <stdint.h>

#define NUM_CELLS  8

/* Push one raw sample set (called every 10ms). */
void adc_avg_push_sample(
        const uint16_t cell_v[NUM_CELLS],
        const uint16_t cell_vr[NUM_CELLS],
        const uint16_t cell_ntc[NUM_CELLS]);

/* Compute 10-sample averages into g_bms (called every 100ms). */
void adc_avg_compute(void);

#endif /* ADC_AVG_H */
