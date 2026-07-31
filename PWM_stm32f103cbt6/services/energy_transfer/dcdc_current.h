/*
 * dcdc_current.h — DCDC current (ADC2) sampling.
 *
 * Architecture: TIM3 TRGO → shared trigger for both ADC1 (voltage) and ADC2 (current).
 *   TIM3 ARR = 55 → timer period = 6.107μs (closest to 6.25μs spec achievable at 72MHz).
 *   ADC2 DMA circular, 16 samples → 100μs effective measurement window.
 *
 * Hardware: STM32F103 ADC2 has a dedicated DMA channel (DMA1 Channel 2).
 * Sample time: 55.5 cycles ≈ 4.6μs (spec = 5μs).
 *
 * Coordination:
 *   - dcdc_current_start/stop mirrors dcdc_voltage_start/stop.
 *   - Both are called together from adc_scan_8cells() context.
 */

#ifndef DCDC_CURRENT_H
#define DCDC_CURRENT_H

#include <stdbool.h>

void dcdc_current_init(void);
void dcdc_current_start(void);
void dcdc_current_stop(void);

#endif /* DCDC_CURRENT_H */
