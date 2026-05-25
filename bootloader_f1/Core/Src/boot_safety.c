#include "boot_safety.h"

#include "main.h"
#include "stm32f1xx_hal.h"

typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    GPIO_PinState inactive;
} boot_output_pin_t;

static const boot_output_pin_t k_output_pins[] = {
    {BAL_CH1_GPIO_Port, BAL_CH1_Pin, GPIO_PIN_RESET},
    {BAL_CH2_GPIO_Port, BAL_CH2_Pin, GPIO_PIN_RESET},
    {BAL_CH3_GPIO_Port, BAL_CH3_Pin, GPIO_PIN_RESET},
    {BAL_CH4_GPIO_Port, BAL_CH4_Pin, GPIO_PIN_RESET},
    {BAL_CH5_GPIO_Port, BAL_CH5_Pin, GPIO_PIN_RESET},
    {BAL_CH6_GPIO_Port, BAL_CH6_Pin, GPIO_PIN_RESET},
    {BAL_CH7_GPIO_Port, BAL_CH7_Pin, GPIO_PIN_RESET},
    {BAL_CH8_GPIO_Port, BAL_CH8_Pin, GPIO_PIN_RESET},
};

void boot_safety_force_outputs_off(void) {
    for (unsigned i = 0u; i < (sizeof(k_output_pins) / sizeof(k_output_pins[0])); ++i) {
        HAL_GPIO_WritePin(k_output_pins[i].port, k_output_pins[i].pin, k_output_pins[i].inactive);
    }
}

bool boot_safety_outputs_are_off(void) {
    for (unsigned i = 0u; i < (sizeof(k_output_pins) / sizeof(k_output_pins[0])); ++i) {
        if (HAL_GPIO_ReadPin(k_output_pins[i].port, k_output_pins[i].pin) != k_output_pins[i].inactive) {
            return false;
        }
    }

    return true;
}
