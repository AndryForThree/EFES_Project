// =========================================================================
// Winbond W25Q32 SPI flash driver
// Author: Dexter Haslem, EFES adaptation by Andrea Viola
// Set the project SPI connection below, initialize GPIO and SPI, then call W25Q32_init
// =========================================================================

#ifndef W25Q32_FLASH_H
#define W25Q32_FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define W25Q32_FLASH_SIZE_BYTES		0x00400000
#define W25Q32_FLASH_SECTOR_BYTES	4096
#define W25Q32_PAGE_BYTES			256

// Project connection settings
#define W25Q32_FLASH_SPI_INSTANCE	SPI2
#define W25Q32_FLASH_CS_GPIO_PORT	FLASH_SPI_nCS_GPIO_Port
#define W25Q32_FLASH_CS_GPIO_PIN	FLASH_SPI_nCS_Pin
#ifndef W25Q32_FLASH_MAX_SCK_KHZ
#define W25Q32_FLASH_MAX_SCK_KHZ	21000
#endif
#define W25Q32_FLASH_RX_DMA			DMA1_Channel5
#define W25Q32_FLASH_TX_DMA			DMA1_Channel6

// Dedicated timer with a 1 MHz counter clock and interrupts disabled
#define W25Q32_FLASH_DELAY_TIMER		TIM3

typedef enum {
	W25Q32_ERASE_SECTOR,
	W25Q32_ERASE_BLOCK_32K,
	W25Q32_ERASE_BLOCK_64K,
	W25Q32_ERASE_CHIP,
	W25Q32_ERASE_COUNT
} W25Q32_erase_type_t;

// =========================================================================
// ----------------------------- PUBLIC FUNCTIONS --------------------------
// =========================================================================

// Main commands for flash
void W25Q32_init(void);
bool W25Q32_read(uint32_t address, void* buffer, size_t length_bytes);
// True while a DMA transfer is still using the caller's buffer
bool W25Q32_transfer_busy(void);
bool W25Q32_program(uint32_t address, const void* buffer, size_t length_bytes);
bool W25Q32_erase(W25Q32_erase_type_t type, uint32_t address);

// Flash power management functions
bool W25Q32_sleep(void);
bool W25Q32_wakeUp(void);

#endif
