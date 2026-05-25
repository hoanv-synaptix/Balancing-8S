/**
 * STM32F1 Bootloader Header (Ported from stm32-bootloader)
 */

#ifndef __BOOTLOADER_H
#define __BOOTLOADER_H

#include "stm32f1xx_hal.h"
#include <stdint.h>

/** Select target MCU family */
#define STM32F1

/** Start address of application space in flash (Slot A) */
#define APP_ADDRESS (uint32_t)0x08004000

/** End address of application space (address of last byte) */
#define END_ADDRESS (uint32_t)0x08011FFF

/** Slot A capacity in bytes */
#define APP_SLOT_SIZE (uint32_t)(END_ADDRESS - APP_ADDRESS + 1u)

/** Start address of application checksum in flash */
#define CRC_ADDRESS (uint32_t)0x08011FFC

/** Start address of Slot B (OTA Download Area) */
#define SLOT_B_ADDRESS (uint32_t)0x08012000
#define SLOT_B_END     (uint32_t)0x0801FFFF
#define SLOT_B_SIZE    (uint32_t)(SLOT_B_END - SLOT_B_ADDRESS + 1u)

/** MCU RAM information (to check whether flash contains valid application) */
#define RAM_BASE SRAM_BASE     
#define RAM_SIZE 0x5000 /* 20KB RAM for STM32F103CBT6 */
#define RAM_END  (RAM_BASE + RAM_SIZE)

/** Bootloader error codes */
enum eBootloaderErrorCodes
{
    BL_OK = 0,      
    BL_NO_APP,      
    BL_SIZE_ERROR,  
    BL_CHKS_ERROR,  
    BL_ERASE_ERROR, 
    BL_WRITE_ERROR, 
    BL_OBP_ERROR    
};

uint8_t Bootloader_Init(void);
uint8_t Bootloader_Erase_SlotA(void);
uint8_t Bootloader_Erase_SlotB(void);

uint8_t Bootloader_FlashBegin(void);
uint8_t Bootloader_FlashNext(uint32_t address, uint64_t data);
uint8_t Bootloader_FlashEnd(void);

uint8_t Bootloader_CopySlotBToSlotA(uint32_t image_size);
uint8_t Bootloader_CheckSlotForApplication(uint32_t app_base, uint32_t slot_size);
uint8_t Bootloader_CheckForApplication(void);
void Bootloader_JumpToApplication(void);

#endif /* __BOOTLOADER_H */
