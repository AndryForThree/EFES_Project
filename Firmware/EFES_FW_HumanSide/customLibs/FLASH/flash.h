#ifndef FLASH_H
#define FLASH_H

#include <stdbool.h>
#include <stdint.h>

#define FLASH_SIZE_BYTES 0x00400000

// Read bytes from the external flash after GPIO and SPI2 initialization.
bool flash_read(uint32_t address, void *data, uint16_t byte_count);

#endif
