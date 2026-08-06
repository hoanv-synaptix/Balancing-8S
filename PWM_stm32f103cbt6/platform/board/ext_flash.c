#include "ext_flash.h"
#include "main.h"
#include <string.h>

extern SPI_HandleTypeDef hspi2;

/* Map generic flash pin names to CubeMX-generated names */
#define FLASH_CS_Pin     FL_SPI2_CS_Pin
#define FLASH_CS_GPIO    FL_SPI2_CS_GPIO_Port
#define FLASH_CLK_Pin    FL_SPI2_CLK_Pin
#define FLASH_CLK_GPIO   FL_SPI2_CLK_GPIO_Port
#define FLASH_MISO_Pin   FL_SPI2_MISO_Pin
#define FLASH_MISO_GPIO  FL_SPI2_MISO_GPIO_Port
#define FLASH_MOSI_Pin   FL_SPI2_MOSI_Pin
#define FLASH_MOSI_GPIO  FL_SPI2_MOSI_GPIO_Port

#define FLASH_CS_LOW()   HAL_GPIO_WritePin(FLASH_CS_GPIO, FLASH_CS_Pin, GPIO_PIN_RESET)
#define FLASH_CS_HIGH()  HAL_GPIO_WritePin(FLASH_CS_GPIO, FLASH_CS_Pin, GPIO_PIN_SET)

#define FLASH_TX_TIMEOUT  100
#define FLASH_RX_TIMEOUT  100

static void MX_SPI2_Init(void) {
    __HAL_RCC_SPI2_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* PB13 = SCK, PB15 = MOSI (AF_PP)
     * PB14 = MISO (input with pull-up) */
    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Pin = FLASH_CLK_Pin | FLASH_MOSI_Pin;
    HAL_GPIO_Init(FLASH_CLK_GPIO, &gpio);

    gpio.Mode = GPIO_MODE_AF_INPUT;
    gpio.Pull = GPIO_PULLUP;
    gpio.Pin = FLASH_MISO_Pin;
    HAL_GPIO_Init(FLASH_MISO_GPIO, &gpio);

    hspi2.Instance = SPI2;
    hspi2.Init.Mode = SPI_MODE_MASTER;
    hspi2.Init.Direction = SPI_DIRECTION_2LINES;
    hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi2.Init.CLKPolarity = SPI_POLARITY_LOW;     /* Mode 0 */
    hspi2.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi2.Init.NSS = SPI_NSS_SOFT;
    hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;  /* 18MHz @ 72MHz APB1 */
    hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    if (HAL_SPI_Init(&hspi2) != HAL_OK) { Error_Handler(); }
}

void ext_flash_init(void) {
    GPIO_InitTypeDef gpio = {0};
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Pin = FLASH_CS_Pin;
    HAL_GPIO_Init(FLASH_CS_GPIO, &gpio);
    FLASH_CS_HIGH();   /* idle */

    MX_SPI2_Init();
}

static bool flash_send_cmd(uint8_t cmd) {
    FLASH_CS_LOW();
    HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi2, &cmd, 1, FLASH_TX_TIMEOUT);
    return (st == HAL_OK);
}

static bool flash_send_cmd_addr(uint8_t cmd, uint32_t addr, uint8_t addr_len) {
    FLASH_CS_LOW();
    if (HAL_SPI_Transmit(&hspi2, &cmd, 1, FLASH_TX_TIMEOUT) != HAL_OK) {
        FLASH_CS_HIGH();
        return false;
    }
    /* MSB first */
    uint8_t buf[4];
    for (int i = addr_len - 1; i >= 0; i--) {
        buf[i] = addr & 0xFF;
        addr >>= 8;
    }
    HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi2, buf, addr_len, FLASH_TX_TIMEOUT);
    if (st != HAL_OK) {
        FLASH_CS_HIGH();
        return false;
    }
    return true;
}

static uint8_t flash_read_status_1(void) {
    uint8_t cmd = FLASH_CMD_READ_STATUS_1;
    uint8_t status = 0xFF;
    FLASH_CS_LOW();
    HAL_SPI_Transmit(&hspi2, &cmd, 1, FLASH_TX_TIMEOUT);
    HAL_SPI_Receive(&hspi2, &status, 1, FLASH_RX_TIMEOUT);
    FLASH_CS_HIGH();
    return status;
}

bool ext_flash_wait_busy(uint32_t timeout_ms) {
    uint32_t start = HAL_GetTick();
    while ((HAL_GetTick() - start) < timeout_ms) {
        if ((flash_read_status_1() & 0x01) == 0) {
            return true;  /* BSY cleared */
        }
    }
    return false;
}

static bool flash_write_enable(void) {
    if (!flash_send_cmd(FLASH_CMD_WRITE_ENABLE)) return false;
    FLASH_CS_HIGH();
    /* Confirm WEL bit set */
    uint8_t s = flash_read_status_1();
    return (s & 0x02) != 0;
}

bool ext_flash_read_jedec_id(uint32_t *id) {
    if (id == NULL) return false;
    uint8_t cmd = FLASH_CMD_READ_JEDEC_ID;
    uint8_t rx[3] = {0};
    FLASH_CS_LOW();
    HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi2, &cmd, 1, FLASH_TX_TIMEOUT);
    if (st == HAL_OK) {
        HAL_SPI_Receive(&hspi2, rx, 3, FLASH_RX_TIMEOUT);
    }
    FLASH_CS_HIGH();
    *id = ((uint32_t)rx[0] << 16) | ((uint32_t)rx[1] << 8) | rx[2];
    return (*id != 0xFFFFFF && *id != 0x000000);
}

bool ext_flash_read(uint32_t addr, uint8_t *buf, uint32_t len) {
    if (buf == NULL || len == 0) return false;
    if (!flash_send_cmd_addr(FLASH_CMD_READ_DATA, addr, 3)) return false;
    HAL_StatusTypeDef st = HAL_SPI_Receive(&hspi2, buf, len, FLASH_RX_TIMEOUT * (1 + len / 16));
    FLASH_CS_HIGH();
    return (st == HAL_OK);
}

bool ext_flash_write_page(uint32_t addr, const uint8_t *buf, uint32_t len) {
    if (buf == NULL || len == 0 || len > FLASH_EXT_PAGE_SIZE) return false;
    if (addr & (FLASH_EXT_PAGE_SIZE - 1)) return false;  /* must be page-aligned */
    if (!flash_write_enable()) return false;
    if (!flash_send_cmd_addr(FLASH_CMD_PAGE_PROGRAM, addr, 3)) return false;
    HAL_StatusTypeDef st = HAL_SPI_Transmit(&hspi2, (uint8_t *)buf, len, FLASH_TX_TIMEOUT);
    FLASH_CS_HIGH();
    if (st != HAL_OK) return false;
    return ext_flash_wait_busy(100);
}

bool ext_flash_erase_sector(uint32_t addr) {
    if (!flash_write_enable()) return false;
    if (!flash_send_cmd_addr(FLASH_CMD_SECTOR_ERASE, addr, 3)) return false;
    FLASH_CS_HIGH();
    return ext_flash_wait_busy(2000);
}

bool ext_flash_erase_block(uint32_t addr) {
    if (!flash_write_enable()) return false;
    if (!flash_send_cmd_addr(FLASH_CMD_BLOCK_ERASE, addr, 3)) return false;
    FLASH_CS_HIGH();
    return ext_flash_wait_busy(5000);
}

bool ext_flash_erase_chip(void) {
    if (!flash_send_cmd(FLASH_CMD_CHIP_ERASE)) return false;
    FLASH_CS_HIGH();
    return ext_flash_wait_busy(60000);
}