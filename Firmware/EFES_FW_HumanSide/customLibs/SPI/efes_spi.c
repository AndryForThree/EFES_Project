#include "efes_spi.h"

// Maximum unsuccessful status reads per wait, independent of the system tick.
enum { SPI_POLL_LIMIT = 100000 };

static bool SPI_waitStatus(SPI_TypeDef *spi, uint32_t mask, uint32_t expected) {
	for (uint32_t attempt = 0; attempt < SPI_POLL_LIMIT; ++attempt) {
		if ((spi->SR & mask) == expected) {
			return true;
		}
	}

	return false;
}

bool SPI_init(SPI_TypeDef *spi, SPI_Mode mode, SPI_Prescaler prescaler) {
	volatile uint32_t *clockEnable;
	volatile uint32_t *reset;
	uint32_t clockBit;

	if ((unsigned)mode > EFES_SPI_MODE_3 || (unsigned)prescaler > EFES_SPI_DIV_256) {
		return false;
	}

	if (spi == SPI1) {
		clockEnable = &RCC->APB2ENR;
		reset = &RCC->APB2RSTR;
		clockBit = 1U << 12;
	} else if (spi == SPI2) {
		clockEnable = &RCC->APB1ENR1;
		reset = &RCC->APB1RSTR1;
		clockBit = 1U << 14;
	} else if (spi == SPI3) {
		clockEnable = &RCC->APB1ENR1;
		reset = &RCC->APB1RSTR1;
		clockBit = 1U << 15;
	} else {
		return false;
	}

	*clockEnable |= clockBit;
	(void)*clockEnable;
	*reset |= clockBit;
	*reset &= ~clockBit;

	// SSM and SSI give the master a software-managed, inactive internal NSS.
	spi->CR1 = (1U << 9) | (1U << 8) | (1U << 2)         // SSM, SSI, MSTR
		| ((uint32_t)prescaler << 3) | (uint32_t)mode;     // BR, CPOL, CPHA
	spi->CR2 = (7U << 8) | (1U << 12);                    // DS = 8 bits, FRXTH = 1 byte
	spi->CR1 |= 1U << 6;                                  // SPE

	return true;
}

bool SPI_transfer(SPI_TypeDef *spi, const uint8_t *tx, uint8_t *rx, size_t length) {
	if (length == 0) {
		return true;
	}

	// Byte accesses to DR prevent the peripheral from packing two frames.
	volatile uint8_t *data = (volatile uint8_t *)&spi->DR;
	for (size_t i = 0; i < length; ++i) {
		if (!SPI_waitStatus(spi, 1U << 1, 1U << 1)) { // TXE
			return false;
		}

		uint8_t outgoing = 0xFF;
		if (tx != NULL) {
			outgoing = tx[i];
		}
		*data = outgoing;

		if (!SPI_waitStatus(spi, 1U << 0, 1U << 0)) { // RXNE
			return false;
		}

		uint8_t incoming = *data;
		if (rx != NULL) {
			rx[i] = incoming;
		}
	}

	// Wait for the TX FIFO and shifter to finish before the caller can release CS.
	return SPI_waitStatus(spi, (3U << 11) | (1U << 7), 0); // FTLVL, BSY
}
