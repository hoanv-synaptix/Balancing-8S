#ifndef STM32F1XX_HAL_H
#define STM32F1XX_HAL_H

#include <stdint.h>
#include <stddef.h>

typedef enum {
    HAL_OK = 0,
    HAL_ERROR = 1
} HAL_StatusTypeDef;

typedef struct { int unused; } SPI_HandleTypeDef;
typedef struct { int unused; } GPIO_TypeDef;
typedef struct {
    uint32_t Prescaler;
    uint32_t CounterMode;
    uint32_t Period;
    uint32_t ClockDivision;
    uint32_t AutoReloadPreload;
} TIM_InitTypeDef;
typedef struct {
    uint32_t OCMode;
    uint32_t Pulse;
    uint32_t OCPolarity;
    uint32_t OCFastMode;
} TIM_OC_InitTypeDef;
typedef struct {
    void *Instance;
    TIM_InitTypeDef Init;
    uint32_t Counter;
    uint32_t Compare;
} TIM_HandleTypeDef;
typedef struct { int unused; } DMA_HandleTypeDef;
typedef uint16_t GPIO_PinState;

#define GPIO_PIN_RESET ((GPIO_PinState)0u)
#define GPIO_PIN_SET   ((GPIO_PinState)1u)
#define GPIO_PIN_9     0x0200u
#define GPIO_PIN_13    0x2000u
#define GPIO_PIN_14    0x4000u
#define GPIO_PIN_15    0x8000u

extern GPIO_TypeDef *GPIOA;
extern GPIO_TypeDef *GPIOB;
extern GPIO_TypeDef *GPIOC;
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
uint32_t HAL_GetTick(void);

#define TIM2 ((void *)2)
#define TIM_FLAG_UPDATE 0x0001u
#define TIM_FLAG_CC1 0x0002u
#define TIM_CHANNEL_1 0u
#define TIM_OCMODE_TIMING 0u
#define TIM_OCPOLARITY_HIGH 0u
#define TIM_OCFAST_DISABLE 0u
#define TIM_COUNTERMODE_UP 0u
#define TIM_CLOCKDIVISION_DIV1 0u
#define TIM_AUTORELOAD_PRELOAD_DISABLE 0u

static inline HAL_StatusTypeDef HAL_TIM_Base_Init(TIM_HandleTypeDef *h)
{ (void)h; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_Base_Stop_IT(TIM_HandleTypeDef *h)
{ (void)h; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_Base_Start_IT(TIM_HandleTypeDef *h)
{ (void)h; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_Base_Start(TIM_HandleTypeDef *h)
{ (void)h; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_OC_Init(TIM_HandleTypeDef *h)
{ (void)h; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_OC_ConfigChannel(TIM_HandleTypeDef *h,
                                                          const TIM_OC_InitTypeDef *oc,
                                                          uint32_t channel)
{ (void)h; (void)oc; (void)channel; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_OC_Start_IT(TIM_HandleTypeDef *h,
                                                     uint32_t channel)
{ (void)h; (void)channel; return HAL_OK; }
static inline HAL_StatusTypeDef HAL_TIM_OC_Stop_IT(TIM_HandleTypeDef *h,
                                                    uint32_t channel)
{ (void)h; (void)channel; return HAL_OK; }
static inline void __HAL_TIM_SET_COUNTER(TIM_HandleTypeDef *h, uint32_t v)
{ h->Counter = v; }
static inline uint32_t __HAL_TIM_GET_COUNTER(TIM_HandleTypeDef *h)
{ return h->Counter; }
static inline void __HAL_TIM_SET_COMPARE(TIM_HandleTypeDef *h,
                                          uint32_t channel, uint32_t v)
{ (void)channel; h->Compare = v; }
static inline void __HAL_TIM_CLEAR_FLAG(TIM_HandleTypeDef *h, uint32_t flag)
{ (void)h; (void)flag; }

#endif /* STM32F1XX_HAL_H */
