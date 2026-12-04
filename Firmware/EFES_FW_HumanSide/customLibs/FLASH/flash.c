#include "flash.h"
#include "main.h"
#include "spi.h"

#define FLASH_READ_DATA 0x03
#define FLASH_TIMEOUT_MS 3

bool flash_read(uint32_t address, void *data, uint16_t byte_count) {
	if (address >= FLASH_SIZE_BYTES || byte_count > FLASH_SIZE_BYTES - address) {
		return false;
	}

	uint8_t command[] = {
		FLASH_READ_DATA,
		(uint8_t)(address >> 16),
		(uint8_t)(address >> 8),
		(uint8_t)address
	};

	HAL_GPIO_WritePin(FLASH_SPI_nCS_GPIO_Port, FLASH_SPI_nCS_Pin, GPIO_PIN_RESET);
	bool ok = HAL_SPI_Transmit(&hspi2, command, sizeof(command), FLASH_TIMEOUT_MS) == HAL_OK &&
		HAL_SPI_Receive(&hspi2, data, byte_count, FLASH_TIMEOUT_MS) == HAL_OK;
	HAL_GPIO_WritePin(FLASH_SPI_nCS_GPIO_Port, FLASH_SPI_nCS_Pin, GPIO_PIN_SET);
	return ok;
}
