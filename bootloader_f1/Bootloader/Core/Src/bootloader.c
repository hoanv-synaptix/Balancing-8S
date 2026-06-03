/**
 * STM32F1 Bootloader Source (Ported from stm32-bootloader)
 */

#include "bootloader.h"

/* Function pointer for jumping to user application. */
typedef void (*pFunction)(void);

static uint8_t address_range_is_writable(uint32_t address, uint32_t size)
{
    if ((address & 0x1u) != 0u || size == 0u) {
        return 0u;
    }

    uint32_t end = address + size - 1u;
    if (end < address) {
        return 0u;
    }

    uint8_t in_slot_a = (address >= APP_ADDRESS) && (end <= END_ADDRESS);
    uint8_t in_slot_b = (address >= SLOT_B_ADDRESS) && (end <= SLOT_B_END);
    return (in_slot_a || in_slot_b);
}

static uint8_t erase_region(uint32_t start_address, uint32_t size)
{
    uint32_t PageError = 0;
    FLASH_EraseInitTypeDef pEraseInit;
    HAL_StatusTypeDef status;

    if ((start_address % FLASH_PAGE_SIZE) != 0u ||
        (size == 0u) ||
        ((size % FLASH_PAGE_SIZE) != 0u)) {
        return BL_SIZE_ERROR;
    }

    pEraseInit.TypeErase = FLASH_TYPEERASE_PAGES;
    pEraseInit.PageAddress = start_address;
    pEraseInit.NbPages = size / FLASH_PAGE_SIZE;

    HAL_FLASH_Unlock();
    status = HAL_FLASHEx_Erase(&pEraseInit, &PageError);
    HAL_FLASH_Lock();

    return (status == HAL_OK) ? BL_OK : BL_ERASE_ERROR;
}

static uint8_t stack_pointer_is_valid(uint32_t sp)
{
    return (sp >= RAM_BASE) && (sp <= RAM_END) && ((sp & 0x3u) == 0u);
}

static uint8_t reset_vector_is_valid(uint32_t reset, uint32_t app_base, uint32_t slot_size)
{
    uint32_t reset_address = reset & ~0x1u;

    return ((reset & 0x1u) == 1u) &&
           (reset_address >= (app_base + 8u)) &&
           (reset_address < (app_base + slot_size));
}

static uint8_t image_vectors_are_valid(uint32_t storage_base, uint32_t runtime_base, uint32_t image_size)
{
    if (image_size < 8u) {
        return 0u;
    }

    uint32_t app_sp = *(volatile uint32_t *)storage_base;
    uint32_t app_reset = *(volatile uint32_t *)(storage_base + 4u);

    return stack_pointer_is_valid(app_sp) &&
           reset_vector_is_valid(app_reset, runtime_base, image_size);
}

/**
 * @brief  Initialize the bootloader
 */
uint8_t Bootloader_Init(void)
{
    return BL_OK;
}

/**
 * @brief  Erase the application space (Slot A)
 */
uint8_t Bootloader_Erase_SlotA(void)
{
    return erase_region(APP_ADDRESS, APP_SLOT_SIZE);
}

/**
 * @brief  Erase the OTA buffer space (Slot B)
 */
uint8_t Bootloader_Erase_SlotB(void)
{
    return erase_region(SLOT_B_ADDRESS, SLOT_B_SIZE);
}

/**
 * @brief  Begin flash programming
 */
uint8_t Bootloader_FlashBegin(void)
{
    HAL_FLASH_Unlock();
    return BL_OK;
}

/**
 * @brief  Program 64-bit data into flash (STM32F1 programs 16-bit half-words)
 */
uint8_t Bootloader_FlashNext(uint32_t address, uint64_t data)
{
    HAL_StatusTypeDef status;

    if (!address_range_is_writable(address, sizeof(data))) {
        return BL_SIZE_ERROR;
    }

    /* F103 can only program half-words (16 bits) at a time */
    for (int i = 0; i < 4; i++) {
        uint16_t halfword = (uint16_t)((data >> (16 * i)) & 0xFFFF);
        status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, address + (i * 2), halfword);
        if (status != HAL_OK) {
            return BL_WRITE_ERROR;
        }
    }

    return BL_OK;
}

uint8_t Bootloader_CopySlotBToSlotA(uint32_t image_size)
{
    if (image_size == 0u || image_size > APP_SLOT_SIZE || image_size > SLOT_B_SIZE) {
        return BL_SIZE_ERROR;
    }

    if (!image_vectors_are_valid(SLOT_B_ADDRESS, APP_ADDRESS, image_size)) {
        return BL_CHKS_ERROR;
    }

    uint8_t status = Bootloader_Erase_SlotA();
    if (status != BL_OK) {
        return status;
    }

    status = Bootloader_FlashBegin();
    if (status != BL_OK) {
        return status;
    }

    uint32_t src = SLOT_B_ADDRESS + 8u;
    uint32_t dst = APP_ADDRESS + 8u;
    uint32_t remaining = image_size - 8u;

    while (remaining > 0u) {
        uint64_t data = 0xFFFFFFFFFFFFFFFFull;
        uint32_t chunk = (remaining >= 8u) ? 8u : remaining;

        for (uint32_t i = 0u; i < chunk; i++) {
            data &= ~((uint64_t)0xFFu << (i * 8u));
            data |= ((uint64_t)(*(volatile uint8_t *)(src + i)) << (i * 8u));
        }

        status = Bootloader_FlashNext(dst, data);
        if (status != BL_OK) {
            Bootloader_FlashEnd();
            return status;
        }

        src += 8u;
        dst += 8u;
        remaining -= chunk;
    }

    uint64_t vectors = 0xFFFFFFFFFFFFFFFFull;
    for (uint32_t i = 0u; i < 8u; i++) {
        vectors &= ~((uint64_t)0xFFu << (i * 8u));
        vectors |= ((uint64_t)(*(volatile uint8_t *)(SLOT_B_ADDRESS + i)) << (i * 8u));
    }

    status = Bootloader_FlashNext(APP_ADDRESS, vectors);
    if (status != BL_OK) {
        Bootloader_FlashEnd();
        return status;
    }

    Bootloader_FlashEnd();

    return Bootloader_CheckForApplication();
}

/**
 * @brief  Finish flash programming
 */
uint8_t Bootloader_FlashEnd(void)
{
    HAL_FLASH_Lock();
    return BL_OK;
}

/**
 * @brief  Check if a valid application exists in a slot
 */
uint8_t Bootloader_CheckSlotForApplication(uint32_t app_base, uint32_t slot_size)
{
    if (image_vectors_are_valid(app_base, app_base, slot_size)) {
        return BL_OK;
    }

    return BL_NO_APP;
}

/**
 * @brief  Check if a valid application exists in Slot A
 */
uint8_t Bootloader_CheckForApplication(void)
{
    return Bootloader_CheckSlotForApplication(APP_ADDRESS, APP_SLOT_SIZE);
}

/**
 * @brief  Jump to the application in Slot A
 */
void Bootloader_JumpToApplication(void)
{
    if (Bootloader_CheckForApplication() != BL_OK) {
        return;
    }

    uint32_t JumpAddress = *(__IO uint32_t *)(APP_ADDRESS + 4);
    pFunction JumpToApp = (pFunction)JumpAddress;
    uint32_t app_sp = *(__IO uint32_t *)APP_ADDRESS;

    __disable_irq();

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;

    for (uint32_t i = 0u; i < 8u; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    HAL_RCC_DeInit();
    HAL_DeInit();

    SCB->VTOR = APP_ADDRESS;
    __set_MSP(app_sp);
    __DSB();
    __ISB();

    __enable_irq();
    JumpToApp();

    while (1) {
    }
}
