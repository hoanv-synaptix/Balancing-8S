#ifndef EXT_FLASH_H
#define EXT_FLASH_H

#include <stdint.h>
#include <stdbool.h>
#include "stm32f1xx_hal.h"

/* 64Mb external flash over SPI2 (PB12=CS, PB13=CLK, PB14=MISO, PB15=MOSI).
 * Common parts: W25Q64 (64Mbit = 8Mbyte), MX25R64.
 * Driver is command-only — no filesystem. Use this for raw sector read/write/erase. */

/* Standard SPI flash commands (W25Q64 compatible) */
#define FLASH_CMD_READ_DATA      0x03
#define FLASH_CMD_PAGE_PROGRAM   0x02
#define FLASH_CMD_SECTOR_ERASE   0x20   /* 4KB sector */
#define FLASH_CMD_BLOCK_ERASE    0xD8   /* 64KB block */
#define FLASH_CMD_READ_STATUS_1  0x05
#define FLASH_CMD_WRITE_ENABLE   0x06
#define FLASH_CMD_READ_JEDEC_ID  0x9F
#define FLASH_CMD_CHIP_ERASE     0xC7

#define FLASH_SECTOR_SIZE        4096
#define FLASH_EXT_PAGE_SIZE      256

extern SPI_HandleTypeDef hspi2;

/* Initialize SPI2 + CS pin (CS held high when idle) */
void ext_flash_init(void);

/* Read JEDEC ID (manufacturer + memory type + capacity).
 * Returns true if a known flash responded (ID != 0xFFFFFF). */
bool ext_flash_read_jedec_id(uint32_t *id);

/* Wait until flash is not busy (BSY bit = 0 in status reg 1) */
bool ext_flash_wait_busy(uint32_t timeout_ms);

/* Read `len` bytes from `addr` into `buf`. len must not cross sector boundary. */
bool ext_flash_read(uint32_t addr, uint8_t *buf, uint32_t len);

/* Write `len` bytes (≤ 1 page = 256 bytes) to `addr`.
 * `addr` must be page-aligned. Erase sector first if needed. */
bool ext_flash_write_page(uint32_t addr, const uint8_t *buf, uint32_t len);

/* Erase 4KB sector containing `addr`. */
bool ext_flash_erase_sector(uint32_t addr);

/* Erase 64KB block containing `addr`. */
bool ext_flash_erase_block(uint32_t addr);

/* Erase entire chip. May take 30-200s. */
bool ext_flash_erase_chip(void);

#endif /* EXT_FLASH_H */