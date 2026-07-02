#include "dcdc_current.h"
#include "main.h"
#include "bms_data.h"
#include "stm32f103xb.h"

extern ADC_HandleTypeDef hadc2;
extern TIM_HandleTypeDef htim3;

#define DCDC_I_DMA_SIZE  16   /* 16 samples @ 100μs trigger = 1.6ms total, output rate 625Hz */

static int16_t s_dcdc_i_buf[DCDC_I_DMA_SIZE];
DMA_HandleTypeDef hdma_adc2;
static volatile bool s_running = false;

/* Forward declarations — defined in dcdc_voltage.c */
extern void dcdc_voltage_stop(void);
extern void dcdc_voltage_start(void);

/* DMA transfer complete callback (fires when all 16 samples collected).
 * Average the buffer and store to g_bms. */
void HAL_DMAConvCpltCallback_DCDC_I(DMA_HandleTypeDef *hdma) {
    (void)hdma;
    int32_t sum = 0;
    for (int i = 0; i < DCDC_I_DMA_SIZE; i++) {
        sum += s_dcdc_i_buf[i];
    }
    g_bms.adc_dcdc_current = (int16_t)(sum / DCDC_I_DMA_SIZE);
}

/* DMA half-transfer callback — also average (keeps latency low). */
void HAL_DMAHalfConvCpltCallback_DCDC_I(DMA_HandleTypeDef *hdma) {
    (void)hdma;
    int32_t sum = 0;
    for (int i = 0; i < DCDC_I_DMA_SIZE; i++) {
        sum += s_dcdc_i_buf[i];
    }
    g_bms.adc_dcdc_current = (int16_t)(sum / DCDC_I_DMA_SIZE);
}

void dcdc_current_init(void) {
    /* DMA1 Channel 2 for ADC2.
     * DMA1 Ch2 is the dedicated channel for ADC2 on STM32F103. */
    __HAL_RCC_DMA1_CLK_ENABLE();

    hdma_adc2.Instance = DMA1_Channel2;
    hdma_adc2.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_adc2.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_adc2.Init.MemInc = DMA_MINC_ENABLE;
    hdma_adc2.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc2.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_adc2.Init.Mode = DMA_CIRCULAR;
    hdma_adc2.Init.Priority = DMA_PRIORITY_MEDIUM;
    if (HAL_DMA_Init(&hdma_adc2) != HAL_OK) { while (1); }

    __HAL_LINKDMA(&hadc2, DMA_Handle, hdma_adc2);

    HAL_NVIC_SetPriority(DMA1_Channel2_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel2_IRQn);
}

void dcdc_current_start(void) {
    if (s_running) return;
    s_running = true;

    /* Configure ADC2 for TIM3_TRGO external trigger, single channel (IN1 DCDC I).
     * Same trigger source as ADC1 (TIM3 TRGO), shared timer for both DCDC V and I.
     * F1: ADC_EXTSEL = 010 (TIM3 TRGO), EXTTRIG bit 20. */
    ADC2->CR2 = (ADC2->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG))
                | (0x2U << 17)     /* EXTSEL = 010 (TIM3 TRGO) */
                | (0x1U << 20);   /* EXTEN = 01 (rising edge) + EXTTRIG enabled */

    /* Single conversion, no scan, no interrupts. */
    ADC2->CR1 = 0;

    /* Sample time for channel 1 (PA7): 55.5 cycles ≈ 6.17μs @ 9MHz (spec = 6.25μs). */
    ADC2->SMPR1 &= ~(7U << (1 * 3));
    ADC2->SMPR1 |= (4U << (1 * 3));  /* 0b100 = 55.5 cycles */

    /* Single rank. */
    ADC2->SQR1 = 0;

    /* Enable DMA mode. */
    ADC2->CR2 |= ADC_CR2_DMA;

    HAL_ADC_Start_DMA(&hadc2, (uint32_t *)s_dcdc_i_buf, DCDC_I_DMA_SIZE);
}

void dcdc_current_stop(void) {
    if (!s_running) return;
    s_running = false;
    HAL_ADC_Stop_DMA(&hadc2);

    /* Restore ADC2 to software trigger for adc2_read(). */
    ADC2->CR2 = (ADC2->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG));
}
