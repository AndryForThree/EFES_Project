#include "main.h"
#include "dma.h"
#include "gpio.h"
#include "spi.h"
#include "tim.h"
#include "stm32g4xx_it.h"
#include "SPI-Master.h"
#include "LEDS.h"
#include "LED_HumanSide.h"
#include "W25Q32_flash.h"
#include "flash_assets_generated.h"

#include <string.h>

#define LOADER_BASE 0x90000000
#define LOADER_NOR_TYPE 3
#define FLASH_TIMEOUT_MS 3000
#define PAGE_PROGRAM_ATTEMPTS 8

#if ASSET_PACKAGE_BYTES == 0
#error Generate assets.bin before configuring the Flash Loader target
#endif
#if ASSET_PACKAGE_BYTES > FLASH_ASSET_LIMIT_BYTES
#error Asset package overlaps the configuration partition
#endif

_Static_assert(FLASH_ASSET_LIMIT_BYTES % W25Q32_FLASH_SECTOR_BYTES == 0, "Asset partition must be sector aligned");

// CubeProgrammer's external NOR descriptor
typedef struct {
	char name[100];
	uint16_t type;
	uint32_t address;
	uint32_t size;
	uint32_t page_size;
	uint8_t erased_value;
	struct {
		uint32_t count;
		uint32_t size;
	} sectors[10];
} LoaderStorageInfo;

__attribute__((used, section(".Dev_Info")))
const LoaderStorageInfo StorageInfo = {
	.name = "EFES HumanSide W25Q32",
	.type = LOADER_NOR_TYPE,
	.address = LOADER_BASE,
	.size = FLASH_ASSET_LIMIT_BYTES,
	.page_size = W25Q32_PAGE_BYTES,
	.erased_value = 0xff,
	.sectors = {
		{
			.count = FLASH_ASSET_LIMIT_BYTES / W25Q32_FLASH_SECTOR_BYTES,
			.size = W25Q32_FLASH_SECTOR_BYTES
		}
	}
};

extern uint8_t __loader_bss_start[];
extern uint8_t __loader_bss_end[];
void SystemClock_Config(void);
void DMA1_Channel3_IRQHandler(void);
void DMA1_Channel4_IRQHandler(void);
void DMA1_Channel5_IRQHandler(void);
void DMA1_Channel6_IRQHandler(void);

// CubeProgrammer calls Init directly, with no reset handler in SRAM
__attribute__((section(".loader_vectors"), aligned(256)))
static void (*const vectors[])(void) = {
	[15] = SysTick_Handler,
	[16 + DMA1_Channel3_IRQn] = DMA1_Channel3_IRQHandler,
	[16 + DMA1_Channel4_IRQn] = DMA1_Channel4_IRQHandler,
	[16 + DMA1_Channel5_IRQn] = DMA1_Channel5_IRQHandler,
	[16 + DMA1_Channel6_IRQn] = DMA1_Channel6_IRQHandler
};

static uint32_t verified_bytes;
static uint8_t readback[W25Q32_PAGE_BYTES];

static void led_process(void) {
	LED_HumanSide_process();
	LEDS_process();
}

static void led_flush(void) {
	const uint32_t started_ms = HAL_GetTick();
	do {
		led_process();
	} while (LEDS_spi_busy() && HAL_GetTick() - started_ms < 50);
}

static void led_show_programming(void) {
	LED_HumanSide_setStrip(LED_HUMAN_STRIP_F1, 0);
	LED_HumanSide_setLed(LED_HUMAN_READY, LED_HUMAN_LED_OFF, 0);
	led_flush();
}

static void led_show_ready(void) {
	LED_HumanSide_setStrip(LED_HUMAN_STRIP_OFF, 0);
	LED_HumanSide_setLed(LED_HUMAN_READY, LED_HUMAN_LED_ON, 0);
	led_flush();
}

int Init(void) {
	__disable_irq();
	SysTick->CTRL = 0;
	uint32_t banks = (SCnSCB->ICTR & 0xf) + 1;
	for (uint32_t bank = 0; bank < banks; bank++) {
		NVIC->ICER[bank] = UINT32_MAX;
		NVIC->ICPR[bank] = UINT32_MAX;
	}
	SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
	memset(__loader_bss_start, 0,
			(uintptr_t)__loader_bss_end - (uintptr_t)__loader_bss_start);

	SCB->VTOR = (uint32_t)(uintptr_t)vectors;
	__set_BASEPRI(0);
	__DSB();
	__ISB();
	__enable_irq();

	if (HAL_Init() != HAL_OK) {
		return 0;
	}
	SystemClock_Config();
	MX_GPIO_Init();
	MX_DMA_Init();
	MX_SPI2_Init();
	MX_TIM3_Init();
	W25Q32_init();

	MX_SPI1_Init();
	SPI_init(SPI1, false, false, false);
	MX_TIM17_Init();
	HAL_GPIO_WritePin(PERIPH_SPI_nCS_DISPLAY_GPIO_Port, PERIPH_SPI_nCS_DISPLAY_Pin, GPIO_PIN_SET);
	LEDS_init();
	LED_HumanSide_init();
	LED_HumanSide_setLed(LED_HUMAN_ALIVE, LED_HUMAN_LED_BLINK, 1000);
	led_show_programming();
	return 1;
}

static bool valid_range(uint32_t address, uint32_t size) {
	if (address < LOADER_BASE || address >= LOADER_BASE + FLASH_ASSET_LIMIT_BYTES) {
		return false;
	}
	return size <= LOADER_BASE + FLASH_ASSET_LIMIT_BYTES - address;
}

static bool read_flash(uint32_t offset, void* buffer, uint32_t size) {
	uint32_t started_ms = HAL_GetTick();
	while (!W25Q32_read(offset, buffer, size)) {
		led_process();
		if (HAL_GetTick() - started_ms >= FLASH_TIMEOUT_MS) {
			return false;
		}
	}
	while (W25Q32_transfer_busy()) {
		led_process();
		if (HAL_GetTick() - started_ms >= FLASH_TIMEOUT_MS) {
			return false;
		}
	}
	return true;
}

int Read(uint32_t address, uint32_t size, uint8_t* buffer) {
	if (!valid_range(address, size) || size == 0) {
		return 0;
	}
	return read_flash(address - LOADER_BASE, buffer, size);
}

int SectorErase(uint32_t first_address, uint32_t last_address) {
	if (!valid_range(first_address, 1) || !valid_range(last_address, 1) || first_address > last_address) {
		return 0;
	}

	uint32_t offset = first_address - LOADER_BASE;
	offset -= offset % W25Q32_FLASH_SECTOR_BYTES;
	if (offset < verified_bytes) {
		verified_bytes = offset;
	}
	led_show_programming();
	uint32_t last = last_address - LOADER_BASE;
	for (; offset <= last; offset += W25Q32_FLASH_SECTOR_BYTES) {
		uint32_t started_ms = HAL_GetTick();
		while (!W25Q32_erase(W25Q32_ERASE_SECTOR, offset)) {
			led_process();
			if (HAL_GetTick() - started_ms >= FLASH_TIMEOUT_MS) {
				return 0;
			}
		}
	}

	// The driver starts reads only once the chip has finished erasing
	return read_flash(offset - 1, readback, 1) && readback[0] == 0xff;
}

int Write(uint32_t address, uint32_t size, uint8_t* buffer) {
	if (!valid_range(address, size) || size == 0) {
		return 0;
	}

	uint32_t first = address - LOADER_BASE;
	uint32_t offset = first;
	while (size != 0) {
		uint32_t length = W25Q32_PAGE_BYTES - offset % W25Q32_PAGE_BYTES;
		if (size < length) {
			length = size;
		}
		bool verified = false;
		for (unsigned int attempt = 0; attempt < PAGE_PROGRAM_ATTEMPTS; attempt++) {
			uint32_t started_ms = HAL_GetTick();
			while (!W25Q32_program(offset, buffer, length)) {
				led_process();
				if (HAL_GetTick() - started_ms >= FLASH_TIMEOUT_MS) {
					return 0;
				}
			}
			// Read waits for the page program to finish
			if (!read_flash(offset, readback, length)) {
				return 0;
			}
			if (memcmp(readback, buffer, length) == 0) {
				verified = true;
				break;
			}
		}
		if (!verified) {
			return 0;
		}
		offset += length;
		buffer += length;
		size -= length;
	}

	if (first <= verified_bytes && offset > verified_bytes) {
		verified_bytes = offset;
	}
	if (verified_bytes >= ASSET_PACKAGE_BYTES) {
		led_show_ready();
	}
	return 1;
}
