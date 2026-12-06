#include "w25_flash.h"
#include "main.h"
#include "SPI-Master.h"

// Based on tom01h/winbond-w25-flash-drv at d0550f4, licensed under MIT
#define OP_WRITE_ENABLE			0x06
#define OP_WRITE_DISABLE			0x04
#define OP_WRITE_ENABLE_VOLREG	0x50
#define OP_READ_STATUS_1			0x05
#define OP_READ_STATUS_2			0x35
#define OP_READ_STATUS_3			0x15
#define OP_READ_DATA				0x03
#define OP_FAST_READ				0x0B
#define OP_PAGE_PROGRAM			0x02
#define OP_SECTOR_ERASE			0x20
#define OP_BLOCK_ERASE_32K		0x52
#define OP_BLOCK_ERASE_64K		0xD8
#define OP_CHIP_ERASE			0xC7
#define OP_ERASEPROG_SUSPEND		0x75
#define OP_ERASEPROG_RESUME		0x7A
#define OP_POWER_DOWN			0xB9
#define OP_RELEASE_POWER_DOWN	0xAB
#define OP_READ_JEDEC_ID			0x9F
#define OP_READ_UNIQUE_ID		0x4B

#define STATUS_BUSY				(1 << 0)
#define STATUS_WRITE_ENABLE		(1 << 1)

#define W25Q32_PAGE_BYTES		256
#define W25Q32_BLOCK_32K_BYTES	(32 * 1024)
#define W25Q32_BLOCK_64K_BYTES	(64 * 1024)
#define W25Q32_MANUFACTURER_ID	0xEF
#define W25Q32_MEMORY_TYPE_IQ	0x40
#define W25Q32_MEMORY_TYPE_IM	0x70
#define W25Q32_CAPACITY_ID		0x16
#define WAKE_DELAY_US			3

// Allow for the W25Q32JV worst-case operation times and tick granularity
#define PROGRAM_TIMEOUT_MS		5
#define SECTOR_TIMEOUT_MS		500
#define BLOCK_32K_TIMEOUT_MS	1700
#define BLOCK_64K_TIMEOUT_MS	2100
#define CHIP_TIMEOUT_MS			51000

static const SPI_Device* flash_device;
static bool initialized;
static bool powered_down;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static void delay_us(uint16_t duration_us) {
	uint32_t cycles_per_us = (SystemCoreClock + 999999) / 1000000;
	uint32_t delay_cycles = cycles_per_us * duration_us;
	uint32_t start_cycles = DWT->CYCCNT;
	while (DWT->CYCCNT - start_cycles < delay_cycles) {
	}
}

static bool transfer_raw(const uint8_t* command, size_t command_bytes,
						 const uint8_t* tx, uint8_t* rx, size_t length_bytes) {
	if (flash_device == NULL || !SPI_select(flash_device)) {
		return false;
	}

	SPI_send(flash_device, command, command_bytes);
	if (length_bytes != 0) {
		SPI_transfer(flash_device, tx, rx, length_bytes);
	}
	SPI_deselect(flash_device);
	return true;
}

static bool transfer(const uint8_t* command, size_t command_bytes,
					 const uint8_t* tx, uint8_t* rx, size_t length_bytes) {
	if (powered_down && !w25_flash_wakeUp()) {
		return false;
	}

	return transfer_raw(command, command_bytes, tx, rx, length_bytes);
}

static bool transfer_at(uint8_t opcode, uint32_t address, const uint8_t* tx,
						uint8_t* rx, size_t length_bytes) {
	const uint8_t command[] = {
		opcode,
		(uint8_t)(address >> 16),
		(uint8_t)(address >> 8),
		(uint8_t)address,
		0
	};
	size_t command_bytes = sizeof(command) - 1;
	if (opcode == OP_FAST_READ) {
		// Fast read needs one dummy byte after the address
		command_bytes++;
	}
	return transfer(command, command_bytes, tx, rx, length_bytes);
}

static bool address_in_range(uint32_t address, size_t length_bytes) {
	return address < W25_FLASH_SIZE_BYTES && length_bytes <= W25_FLASH_SIZE_BYTES - address;
}

static bool send_opcode(uint8_t opcode) {
	return transfer(&opcode, 1, NULL, NULL, 0);
}

static bool read_status(uint8_t opcode, uint8_t* status) {
	if (status == NULL) {
		return false;
	}

	return transfer(&opcode, 1, NULL, status, 1);
}

static bool is_ready(void) {
	uint8_t status;
	return read_status(OP_READ_STATUS_1, &status) && (status & STATUS_BUSY) == 0;
}

static bool wait_for_write(uint32_t timeout_ms) {
	uint32_t start_ms = HAL_GetTick();
	do {
		uint8_t status;
		if (!read_status(OP_READ_STATUS_1, &status)) {
			return false;
		}
		if ((status & STATUS_BUSY) == 0) {
			return (status & STATUS_WRITE_ENABLE) == 0;
		}
	} while (HAL_GetTick() - start_ms < timeout_ms);

	return false;
}

static bool prepare_write(void) {
	uint8_t status;
	return is_ready() &&
		send_opcode(OP_WRITE_ENABLE) &&
		read_status(OP_READ_STATUS_1, &status) &&
		(status & STATUS_WRITE_ENABLE) != 0;
}

static bool write_at(uint8_t opcode, uint32_t address, const uint8_t* buffer,
					 size_t length_bytes, uint32_t timeout_ms) {
	return prepare_write() &&
		transfer_at(opcode, address, buffer, NULL, length_bytes) &&
		wait_for_write(timeout_ms);
}

static bool read_at(uint8_t opcode, uint32_t address, void* buffer, size_t length_bytes) {
	if (	!initialized		||
			buffer == NULL		||
			length_bytes == 0	||
			!address_in_range(address, length_bytes)) {
		return false;
	}

	return is_ready() && transfer_at(opcode, address, NULL, buffer, length_bytes);
}

static bool erase_at(uint8_t opcode, uint32_t address, size_t erase_bytes, uint32_t timeout_ms) {
	if (	!initialized				||
			address % erase_bytes != 0	||
			!address_in_range(address, erase_bytes)) {
		return false;
	}

	return write_at(opcode, address, NULL, 0, timeout_ms);
}

// =========================================================================
// ----------------------------- PUBLIC FUNCTIONS --------------------------
// =========================================================================

bool w25_flash_init(void) {
	if (initialized) {
		Error_Handler();
	}
	
	flash_device = SPI_device_create(
						W25_FLASH_SPI_INSTANCE,
						W25_FLASH_CS_GPIO_PORT,
						W25_FLASH_CS_GPIO_PIN,
						W25_FLASH_MAX_SCK_KHZ);
	
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

	// Wake up the flash and Read the 
	uint8_t jedec[3];
	if (!w25_flash_wakeUp() || !w25_flash_read_jedec(jedec)) {
		Error_Handler();
	}

	if (	jedec[0] == W25Q32_MANUFACTURER_ID			&&	// Manufacturer ID must match Winbond
				((jedec[1] == W25Q32_MEMORY_TYPE_IQ)	||	// Memory type must match W25Q32JV IQ/JQ
				(jedec[1] == W25Q32_MEMORY_TYPE_IM))	&&	// Memory type must match W25Q32JV IM/JM
			jedec[2] == W25Q32_CAPACITY_ID) {				// Capacity ID must match 32 Mbit
		initialized = true;
	}
	return initialized;
}

bool w25_flash_read(uint32_t address, void* buffer, size_t length_bytes) {
	return read_at(OP_READ_DATA, address, buffer, length_bytes);
}

bool w25_flash_program(uint32_t address, const void* buffer, size_t length_bytes) {
	if (	!initialized		||
			buffer == NULL		||
			length_bytes == 0	||
			!address_in_range(address, length_bytes)) {
		return false;
	}

	const uint8_t* data = buffer;
	while (length_bytes != 0) {
		size_t page_bytes = W25Q32_PAGE_BYTES - address % W25Q32_PAGE_BYTES;
		if (page_bytes > length_bytes) {
			page_bytes = length_bytes;
		}
		if (!write_at(OP_PAGE_PROGRAM, address, data, page_bytes, PROGRAM_TIMEOUT_MS)) {
			return false;
		}
		address += page_bytes;
		data += page_bytes;
		length_bytes -= page_bytes;
	}

	return true;
}

bool w25_flash_erase_sector(uint32_t address) {
	return erase_at(OP_SECTOR_ERASE, address, W25_FLASH_SECTOR_BYTES, SECTOR_TIMEOUT_MS);
}

// =========================================================================
// --------------------------- ADVANCED FUNCTIONS --------------------------
// =========================================================================

bool w25_flash_read_jedec(uint8_t jedec[3]) {
	if (jedec == NULL) {
		return false;
	}

	const uint8_t opcode = OP_READ_JEDEC_ID;
	return transfer(&opcode, 1, NULL, jedec, 3);
}

bool w25_flash_read_device_id(uint8_t* device_id) {
	if (device_id == NULL) {
		return false;
	}

	const uint8_t command[] = {OP_RELEASE_POWER_DOWN, 0, 0, 0};
	if (!transfer(command, sizeof(command), NULL, device_id, 1)) {
		return false;
	}
	// Allow the chip to leave power-down before the next command
	HAL_Delay(1);
	return true;
}

bool w25_flash_read_unique_id(uint64_t* unique_id) {
	if (unique_id == NULL) {
		return false;
	}

	const uint8_t command[] = {OP_READ_UNIQUE_ID, 0, 0, 0, 0};
	uint8_t response[8];
	if (!transfer(command, sizeof(command), NULL, response, sizeof(response))) {
		return false;
	}

	uint64_t id = 0;
	for (size_t i = 0; i < sizeof(response); i++) {
		id = (id << 8) | response[i];
	}
	*unique_id = id;
	return true;
}

bool w25_flash_status_reg1(uint8_t* status) {
	return read_status(OP_READ_STATUS_1, status);
}

bool w25_flash_status_reg2(uint8_t* status) {
	return read_status(OP_READ_STATUS_2, status);
}

bool w25_flash_status_reg3(uint8_t* status) {
	return read_status(OP_READ_STATUS_3, status);
}

bool w25_flash_fast_read(uint32_t address, void* buffer, size_t length_bytes) {
	return read_at(OP_FAST_READ, address, buffer, length_bytes);
}

bool w25_flash_page_program(uint32_t address, const void* buffer, size_t length_bytes) {
	if (	!initialized														||
			buffer == NULL														||
			length_bytes == 0													||
			length_bytes > W25Q32_PAGE_BYTES - address % W25Q32_PAGE_BYTES			||
			!address_in_range(address, length_bytes)) {
		return false;
	}

	return write_at(OP_PAGE_PROGRAM, address, buffer, length_bytes, PROGRAM_TIMEOUT_MS);
}

bool w25_flash_erase_block_32k(uint32_t address) {
	return erase_at(OP_BLOCK_ERASE_32K, address, W25Q32_BLOCK_32K_BYTES, BLOCK_32K_TIMEOUT_MS);
}

bool w25_flash_erase_block_64k(uint32_t address) {
	return erase_at(OP_BLOCK_ERASE_64K, address, W25Q32_BLOCK_64K_BYTES, BLOCK_64K_TIMEOUT_MS);
}

bool w25_flash_erase_chip(void) {
	return initialized && prepare_write() && send_opcode(OP_CHIP_ERASE) && wait_for_write(CHIP_TIMEOUT_MS);
}

bool w25_flash_write_enable(void) {
	return initialized && send_opcode(OP_WRITE_ENABLE);
}

bool w25_flash_write_disable(void) {
	return initialized && send_opcode(OP_WRITE_DISABLE);
}

bool w25_flash_write_enable_volreg(void) {
	return initialized && send_opcode(OP_WRITE_ENABLE_VOLREG);
}

bool w25_flash_eraseprog_suspend(void) {
	return initialized && send_opcode(OP_ERASEPROG_SUSPEND);
}

bool w25_flash_eraseprog_resume(void) {
	return initialized && send_opcode(OP_ERASEPROG_RESUME);
}

bool w25_flash_sleep(void) {
	if (!initialized) {
		return false;
	}
	if (powered_down) {
		return true;
	}
	if (!is_ready() || !send_opcode(OP_POWER_DOWN)) {
		return false;
	}

	// Allow the chip to enter power-down before the next command
	HAL_Delay(1);
	powered_down = true;
	return true;
}

bool w25_flash_wakeUp(void) {
	if (flash_device == NULL) {
		Error_Handler();
	}

	// Send the power up command
	const uint8_t opcode = OP_RELEASE_POWER_DOWN;
	if (!transfer_raw(&opcode, 1, NULL, NULL, 0)) {
		return false;
	}

	// Allow the chip to leave power-down before the next command
	delay_us(WAKE_DELAY_US);
	powered_down = false;
	return true;
 }
