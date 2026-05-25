#include "boot_jump.h"

#include "bms_image_header.h"
#include "bms_memory_map.h"
#include "stm32f1xx_hal.h"

typedef void (*app_entry_t)(void);

static bool app_base_is_valid(uint32_t app_base) {
    return (app_base == BMS_SLOT_A_BASE) || (app_base == BMS_SLOT_B_BASE);
}

static bool stack_pointer_is_valid(uint32_t sp) {
    return (sp >= BMS_SRAM_BASE) && (sp < BMS_SRAM_END) && ((sp & 0x3u) == 0u);
}

static bool reset_vector_is_valid(uint32_t reset, uint32_t app_base) {
    return (reset >= app_base) &&
           (reset < (app_base + BMS_SLOT_SIZE)) &&
           ((reset & 0x1u) == 1u);
}

bool boot_jump_vectors_are_valid(uint32_t app_base) {
    if (!app_base_is_valid(app_base)) {
        return false;
    }

    uint32_t sp = *(volatile const uint32_t *)app_base;
    uint32_t reset = *(volatile const uint32_t *)(app_base + 4u);
    return stack_pointer_is_valid(sp) &&
           reset_vector_is_valid(reset, app_base) &&
           bms_image_slot_is_valid((const void *)app_base, app_base);
}

void boot_jump_to_app(uint32_t app_base) {
    if (!boot_jump_vectors_are_valid(app_base)) {
        return;
    }

    uint32_t app_sp = *(volatile const uint32_t *)app_base;
    uint32_t app_reset = *(volatile const uint32_t *)(app_base + 4u);

    __disable_irq();

    SysTick->CTRL = 0u;
    SysTick->LOAD = 0u;
    SysTick->VAL = 0u;

    for (uint32_t i = 0u; i < 8u; ++i) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    HAL_DeInit();

    SCB->VTOR = app_base;
    __set_MSP(app_sp);
    __DSB();
    __ISB();

    ((app_entry_t)app_reset)();

    while (1) {
    }
}
