#ifndef FLASH_H
#define FLASH_H

#include <stdint.h>
#include <stdbool.h>
#include "bms_data.h"

/* Internal flash layout (STM32F103CBT6 has 128KB):
 *   0x08000000 - 0x08003FFF  Bootloader (16KB)
 *   0x08004000 - 0x0801FFFF  App firmware
 *   0x0801FC00 - 0x0801FFFF  Backup registers + Option bytes
 *
 * Settings stored at end of flash page before option bytes.
 * Page size = 2KB. We use the last page at 0x0801F800.
 */
#define FLASH_SETTINGS_ADDR   0x0801F800
#ifndef FLASH_PAGE_SIZE
#define FLASH_PAGE_SIZE       2048
#endif

/* Compute CRC32 of a memory region (STM32 CRC peripheral) */
uint32_t flash_crc32(const void *data, uint32_t len);

/* Initialize CRC hardware peripheral (call before settings_load/save) */
void crc_init(void);

/* Load settings from flash. Returns true if valid, false = use defaults. */
bool settings_load(settings_t *s);

/* Save settings to flash (erases page, writes, verifies). */
bool settings_save(const settings_t *s);

/* Validate settings struct (check CRC). */
bool settings_validate(const settings_t *s);

/* Get default settings */
void settings_get_defaults(settings_t *s);

#endif // FLASH_H
