#include "st7789_transport.h"
#include "SPI-Master.h"

static SPI_Device* display;
static bool dma_active;
static bool pixels_open;

bool ST7789_TransportIsIdle(void) {
	return !pixels_open && !dma_active;
}

static void Select(void)
{
	if (!SPI_select(display)) {
		Error_Handler();
	}
}

static void Unselect(void)
{
	SPI_deselect(display);
}

void ST7789_TransportInit(void)
{
	if (dma_active || pixels_open) {
		Error_Handler();
	}
	if (display == NULL) {
		HAL_GPIO_WritePin(ST7789_CS_PORT, ST7789_CS_PIN, GPIO_PIN_SET);
		display = SPI_device_create(ST7789_SPI_PORT, ST7789_CS_PORT, ST7789_CS_PIN, ST7789_SPI_MAX_KHZ);
		SPI_device_setup_dma(display, DMA1_Channel3, DMA1_Channel4);
	}
}

void ST7789_TransportCommand(uint8_t command)
{
	if (dma_active || pixels_open) {
		Error_Handler();
	}
	Select();
	HAL_GPIO_WritePin(ST7789_DC_PORT, ST7789_DC_PIN, GPIO_PIN_RESET);
	SPI_send(display, &command, 1);
	Unselect();
}

void ST7789_TransportData(const uint8_t *data, size_t bytes)
{
	if (dma_active || pixels_open) {
		Error_Handler();
	}
	if (data == NULL || bytes == 0) {
		Error_Handler();
	}
	Select();
	HAL_GPIO_WritePin(ST7789_DC_PORT, ST7789_DC_PIN, GPIO_PIN_SET);
	// Controller parameters only, pixel transfers have their own transaction
	SPI_send(display, data, bytes);
	Unselect();
}

void ST7789_TransportBeginPixels(void)
{
	if (dma_active || pixels_open) {
		Error_Handler();
	}
	pixels_open = true;
	Select();
	HAL_GPIO_WritePin(ST7789_DC_PORT, ST7789_DC_PIN, GPIO_PIN_SET);
}

void ST7789_TransportStartDMA(const uint8_t *data, uint16_t bytes)
{
	if (dma_active) {
		Error_Handler();
	}
	if (!pixels_open || data == NULL || bytes == 0 || (bytes & 1U)) {
		Error_Handler();
	}
	/* Set before enabling DMA: a short transfer may complete immediately */
	dma_active = true;
	SPI_DMA_send(display, data, bytes);
}

void ST7789_TransportEndPixels(void)
{
	if (dma_active) {
		Error_Handler();
	}
	Unselect();
	pixels_open = false;
}

void ST7789_TransportPixelsBlocking(const uint8_t *data, uint16_t bytes)
{
	if (dma_active) {
		Error_Handler();
	}
	if (!pixels_open || data == NULL || bytes == 0 || (bytes & 1U)) {
		Error_Handler();
	}
	/* Main-only, short segments: CS is already low and DC is already high */
	SPI_send(display, data, bytes);
}

bool ST7789_TransportDMAFinished(void) {
	return dma_active && !SPI_DMA_busy(display);
}

void ST7789_TransportFinishDMA(void) {
	dma_active = false;
}
