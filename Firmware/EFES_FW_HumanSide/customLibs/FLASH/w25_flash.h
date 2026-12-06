// =========================================================================
// Winbond W25Q32 SPI flash driver
// Author: Dexter Haslem, EFES adaptation by Andrea Viola
// Set the project SPI connection below, initialize GPIO and SPI, then call w25_flash_init
// =========================================================================

#ifndef W25_FLASH_H
#define W25_FLASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define W25_FLASH_SIZE_BYTES	0x00400000
#define W25_FLASH_SECTOR_BYTES	4096

// Project connection settings
#define W25_FLASH_SPI_INSTANCE		SPI2
#define W25_FLASH_CS_GPIO_PORT		FLASH_SPI_nCS_GPIO_Port
#define W25_FLASH_CS_GPIO_PIN		FLASH_SPI_nCS_Pin
#define W25_FLASH_MAX_SCK_KHZ		10500

// =========================================================================
// ----------------------------- PUBLIC FUNCTIONS --------------------------
// =========================================================================

// Check the flash JEDEC ID
bool w25_flash_init(void);

// Read bytes from the external flash after GPIO and SPI2 initialization
bool w25_flash_read(uint32_t address, void* buffer, size_t length_bytes);

// Program previously erased bytes, splitting the transfer at page boundaries
bool w25_flash_program(uint32_t address, const void* buffer, size_t length_bytes);

// Erase the sector at an address aligned to W25_FLASH_SECTOR_BYTES
bool w25_flash_erase_sector(uint32_t address);

bool w25_flash_sleep(void);
bool w25_flash_wakeUp(void);

// =========================================================================
// --------------------------- ADVANCED FUNCTIONS --------------------------
// =========================================================================

// Read the manufacturer, memory type and capacity bytes in that order
bool w25_flash_read_jedec(uint8_t jedec[3]);
bool w25_flash_read_device_id(uint8_t* device_id);
bool w25_flash_read_unique_id(uint64_t* unique_id);
bool w25_flash_status_reg1(uint8_t* status);
bool w25_flash_status_reg2(uint8_t* status);
bool w25_flash_status_reg3(uint8_t* status);

bool w25_flash_fast_read(uint32_t address, void* buffer, size_t length_bytes);
// Program previously erased bytes within one page
bool w25_flash_page_program(uint32_t address, const void* buffer, size_t length_bytes);
// Pass an address aligned to the corresponding block size
bool w25_flash_erase_block_32k(uint32_t address);
bool w25_flash_erase_block_64k(uint32_t address);
// Erase all contents and wait for completion
bool w25_flash_erase_chip(void);

bool w25_flash_write_enable(void);
bool w25_flash_write_disable(void);
bool w25_flash_write_enable_volreg(void);
// Send the command and use the status registers to check the device state
bool w25_flash_eraseprog_suspend(void);
bool w25_flash_eraseprog_resume(void);


#endif
