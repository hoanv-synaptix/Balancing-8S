#include "dcdc_voltage.h"
#include "main.h"
#include "bms_data.h"
#include "adc.h"
#include "dcdc_current.h"
#include "stm32f103xb.h"

extern ADC_HandleTypeDef hadc1;
extern ADC_HandleTypeDef hadc2;
extern DMA_HandleTypeDef hdma_adc1;
extern TIM_HandleTypeDef htim3;

#define DCDC_V_DMA_SIZE  10   /* 10 samples @ 100μs = 1ms effective rate */

static uint16_t s_dcdc_v_buf[DCDC_V_DMA_SIZE];
static volatile bool s_running = false;

/* DMA transfer complete callback (fires when all 10 samples are collected).
 * Average the buffer and store to g_bms. */
void HAL_DMAConvCpltCallback(DMA_HandleTypeDef *hdma) {
    (void)hdma;
    uint32_t sum = 0;
    for (int i = 0; i < DCDC_V_DMA_SIZE; i++) {
        sum += s_dcdc_v_buf[i];
    }
    g_bms.adc_dcdc_voltage = (uint16_t)(sum / DCDC_V_DMA_SIZE);
}

/* Configure ADC1 for TIM3_TRGO external trigger, single channel (IN6 DCDC V).
 * Uses direct register access — does NOT touch the HAL handle to preserve
 * the cell-scan channel configuration used by adc_scan_8cells(). */
static void dcdc_v_configure_adc(void) {
    /* Trigger: TIM3_TRGO (ADC_EXTSEL = 0b010 for TIM3 TRGO).
     * F1 uses ADC_CR2_EXTTRIG bit 20 to enable external trigger. */
    ADC1->CR2 = (ADC1->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG))
                | (0x2U << 17)     /* EXTSEL = 010 (TIM3 TRGO) */
                | (0x1U << 20);   /* EXTEN = 01 (rising edge) + EXTTRIG enabled */

    /* Single-channel, scan disabled. */
    ADC1->CR1 = (ADC1->CR1 & ~(ADC_CR1_SCAN | ADC_CR1_EOSIE));

    /* Sequencer: single rank. */
    ADC1->SQR1 = 0;  /* L[3:0] = 0 → 1 conversion */

    /* Sample time for channel 6 (IN6): 239.5 cycles (~26.6μs at 9MHz ADCCLK, max on F1). */
    ADC1->SMPR2 &= ~(7U << (6 * 3));
    ADC1->SMPR2 |= (6U << (6 * 3));  /* 0b110 = 239.5 cycles */
}

/* Restore ADC1 to software-trigger mode for adc_scan_8cells(). */
static void dcdc_v_restore_adc_software(void) {
    ADC1->CR2 = (ADC1->CR2 & ~(ADC_CR2_EXTSEL | ADC_CR2_EXTTRIG));
    ADC1->CR1 &= ~(ADC_CR1_EOSIE);
}

void dcdc_voltage_init(void) {
    /* TIM3: 72MHz / 72 = 1MHz → ARR 100-1 = 100μs per update.
     * Update event → TRGO → ADC1 external trigger.
     * TIM3 is free: main.c doesn't use it (only TIM1/2/4 are configured). */
    HAL_TIM_Base_Stop(&htim3);

    htim3.Instance = TIM3;
    htim3.Init.Prescaler = 72 - 1;
    htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim3.Init.Period = 100 - 1;
    htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim3) != HAL_OK) { while (1); }

    TIM_MasterConfigTypeDef mcfg = {0};
    mcfg.MasterOutputTrigger = TIM_TRGO_UPDATE;
    mcfg.MasterSlaveMode = TIM_MASTERSLAVEMODE_ENABLE;
    if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &mcfg) != HAL_OK) { while (1); }

    /* Configure ADC1 for TIM3 external trigger. */
    dcdc_v_configure_adc();

    /* DMA1 Channel1: CIRCULAR mode, 10 samples.
     * MX_ADC1_DMA_Init() was already called by adc_init() (Mode=NORMAL).
     * We change Mode to CIRCULAR here. */
    hdma_adc1.Instance = DMA1_Channel1;
    hdma_adc1.Init.Mode = DMA_CIRCULAR;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK) { while (1); }

    __HAL_LINKDMA(&hadc1, DMA_Handle, hdma_adc1);

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

    /* Init DCDC current DMA (ADC2) — done before starting timers. */
    dcdc_current_init();

    /* Start both DCDC V (ADC1) and DCDC I (ADC2) together. */
    HAL_TIM_Base_Start(&htim3);
    HAL_ADC_Start_DMA(&hadc1, (uint32_t *)s_dcdc_v_buf, DCDC_V_DMA_SIZE);
    dcdc_current_start();
    s_running = true;
}

void dcdc_voltage_stop(void) {
    if (!s_running) return;
    /* Stop both ADC1 (voltage) and ADC2 (current) together. */
    HAL_ADC_Stop_DMA(&hadc1);
    dcdc_current_stop();
    HAL_TIM_Base_Stop(&htim3);
    s_running = false;
    dcdc_v_restore_adc_software();
}

void dcdc_voltage_start(void) {
    if (s_running) return;
    dcdc_v_configure_adc();
    HAL_TIM_Base_Start(&htim3);
    HAL_ADC_Start_DMA(&hadc1, (uint32_t *)s_dcdc_v_buf, DCDC_V_DMA_SIZE);
    dcdc_current_start();
    s_running = true;
}
