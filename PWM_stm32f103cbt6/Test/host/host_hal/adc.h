#ifndef HOST_ADC_H
#define HOST_ADC_H

#include <stdint.h>
#include <stdbool.h>

uint32_t adc_get_vdd_uv(void);
bool ADC_InjectedReadChannel(uint32_t channel, uint16_t *raw_value);
#define ADC_CHANNEL_4 4U

#endif
