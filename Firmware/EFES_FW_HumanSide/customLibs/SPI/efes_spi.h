#ifndef EFES_SPI_H
#define EFES_SPI_H

#include <stdbool.h>
#include <stddef.h>
#include "stm32g431xx.h"

typedef enum {
	EFES_SPI_MODE_0 = 0,
	EFES_SPI_MODE_1,
	EFES_SPI_MODE_2,
	EFES_SPI_MODE_3
} SPI_Mode;

typedef enum {
	EFES_SPI_DIV_2 = 0,
	EFES_SPI_DIV_4,
	EFES_SPI_DIV_8,
	EFES_SPI_DIV_16,
	EFES_SPI_DIV_32,
	EFES_SPI_DIV_64,
	EFES_SPI_DIV_128,
	EFES_SPI_DIV_256
} SPI_Prescaler;


bool SPI_init		(SPI_TypeDef *spi, SPI_Mode mode, SPI_Prescaler prescaler);
bool SPI_transfer	(SPI_TypeDef *spi, const uint8_t *tx, uint8_t *rx, size_t length);

#endif
