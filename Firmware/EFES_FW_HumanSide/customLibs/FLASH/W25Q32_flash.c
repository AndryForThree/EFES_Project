#include "W25Q32_flash.h"
#include "main.h"
#include "SPI-Master.h"

// Based on tom01h/winbond-w25-flash-drv at d0550f4, licensed under MIT
#define OP_WRITE_ENABLE			0x06
#define OP_WRITE_DISABLE		0x04
#define OP_WRITE_ENABLE_VOLREG	0x50
#define OP_READ_STATUS_1		0x05
#define OP_READ_STATUS_2		0x35
#define OP_READ_STATUS_3		0x15
#define OP_READ_DATA			0x03
#define OP_FAST_READ			0x0B
#define OP_PAGE_PROGRAM			0x02
#define OP_SECTOR_ERASE			0x20
#define OP_BLOCK_ERASE_32K		0x52
#define OP_BLOCK_ERASE_64K		0xD8
#define OP_CHIP_ERASE			0xC7
#define OP_ERASEPROG_SUSPEND	0x75
#define OP_ERASEPROG_RESUME		0x7A
#define OP_POWER_DOWN			0xB9
#define OP_RELEASE_POWER_DOWN	0xAB
#define OP_READ_JEDEC_ID		0x9F
#define OP_READ_UNIQUE_ID		0x4B

#define STATUS_BUSY				(1 << 0)
#define STATUS_WRITE_ENABLE		(1 << 1)

#define W25Q32_BLOCK_32K_BYTES	(32 * 1024)
#define W25Q32_BLOCK_64K_BYTES	(64 * 1024)
#define W25Q32_MANUFACTURER_ID	0xEF
#define W25Q32_MEMORY_TYPE_IQ	0x40
#define W25Q32_MEMORY_TYPE_IM	0x70
#define W25Q32_CAPACITY_ID		0x16
#define W25Q32_READ_MAX_SCK_KHZ	50000
#define SPI_MASTER_MAX_SCK_KHZ	75000	// STM32G431 master limit at 3.3 V in voltage range 1
#define WAKE_DELAY_US			30
#define SLEEP_DELAY_US			3
#define W25Q32_CS_HIGH_NS		50
#define NS_PER_SECOND			1000000000

#define INIT_TIMEOUT_MS			10

// State of the Library!
static SPI_Device*	flash_device;	// SPI Slave handler for the SPI-master library
static bool			initialized;	// Is the Flash initialized?
static bool			powered_down;	// Is the flash in Sleep mode?
static uint32_t		cs_high_nops;	// Number of nops perform to wait the for the flash to accept the nCS high command 

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static void delay_nops(uint32_t count) {
	for (uint32_t i = 0; i < count; i++) {
		__NOP();
	}
}

static void delay_us(uint16_t duration_us) {
	TIM_TypeDef* timer = W25Q32_FLASH_DELAY_TIMER;
	timer->CCR1	= duration_us;	// Set the COmpare register with the number of us to count (Timer is set up to count with 1us period)
	timer->EGR	= (1 << 0);		// UG: Reset the counter 
	timer->SR	= ~(1 << 1);	// CC1IF: Clear the previous compare flag
	timer->CR1	|= (1 << 0);	// CEN: Start counting
	
	// busy wait for the delay to finish up
	while ((timer->SR & (1 << 1)) == 0) { // CC1IF: Counter reached CCR1
	}
	timer->CR1 &= ~(1 << 0);	// CEN: Stop counting
}

static bool check_address(uint32_t address, size_t length_bytes) {
	return ((address < W25Q32_FLASH_SIZE_BYTES) && 
			(length_bytes <= W25Q32_FLASH_SIZE_BYTES - address));
}

static bool prepare_SPI (void) {
	// Check if the SPI is busy communicating via DMA
	if (SPI_DMA_busy(flash_device)) {
		return false;
	}

	// In the case the SPI is not communicating, check if the Flash can claim the SPI Bus
	if (!SPI_select(flash_device)) {
		return false;
	}

	// Check if the Flash is ready for a Write command
	uint8_t rx_buffer;
	uint8_t opCode = OP_READ_STATUS_1; 
	SPI_send		(flash_device, &opCode, 1);		// Send the command to Flash
	SPI_receive		(flash_device, &rx_buffer, 1);	// Receive the response from Flash
	SPI_deselect	(flash_device);					// Apply command to Flash (it needs nCS rising edge to apply commands)
	delay_nops		(cs_high_nops);					// Wait for the nCS time needed to accept the High state
	if ((rx_buffer & STATUS_BUSY) != 0) {
		return false;
	}
	
	// Reselect SPI to prepare for next commands
	if (!SPI_select(flash_device)) {
		return false;
	}

	return true;
}

// =========================================================================
// ----------------------------- PUBLIC FUNCTIONS --------------------------
// =========================================================================

void W25Q32_init(void) {
	if (	initialized									||		// Initialize the driver only once
			W25Q32_FLASH_SECTOR_BYTES % W25Q32_PAGE_BYTES != 0	||	// Each sector must contain whole pages
			W25Q32_FLASH_MAX_SCK_KHZ <= 0					||		// The requested SPI clock must be positive
			W25Q32_FLASH_MAX_SCK_KHZ > SPI_MASTER_MAX_SCK_KHZ) {	// The SPI master limit is below the flash limit
		Error_Handler();
	}

	// Initialize the library status
	initialized		= true;
	powered_down	= true;

	// Round up to a whole core cycle
	cs_high_nops = (uint32_t)(((uint64_t)W25Q32_CS_HIGH_NS * SystemCoreClock
								+ NS_PER_SECOND - 1) / NS_PER_SECOND);
	
	// Register the Flash as a Device (Slave) in its SPI Bus
	flash_device = SPI_device_create(
					W25Q32_FLASH_SPI_INSTANCE,
					W25Q32_FLASH_CS_GPIO_PORT,
					W25Q32_FLASH_CS_GPIO_PIN,
					W25Q32_FLASH_MAX_SCK_KHZ);

	// Setup the DMA transfer for SPI communication
	SPI_device_setup_dma(flash_device, W25Q32_FLASH_RX_DMA, W25Q32_FLASH_TX_DMA);
	
	// Wake up the flash  
	uint32_t start_ms = HAL_GetTick();
	while (!W25Q32_wakeUp()) {
		// Check if the wakeUp is rejected for longer than a Maximum Timeout 
		// (timeout is defined arbitrarly by this library)
		if (HAL_GetTick() - start_ms >= INIT_TIMEOUT_MS) {
			Error_Handler();
		}
	} 
}

bool W25Q32_read(uint32_t address, void* buffer, size_t length_bytes) {
	if (	!initialized								||		// The flash must be initialized
			powered_down								||		// The flash must be awake
			buffer == NULL								||		// A destination buffer is required
			length_bytes == 0							||		// The read must contain at least one byte
			!check_address(address, length_bytes)) {			// The entire read must fit in the flash
		Error_Handler();
	}

	// Check if the Flash and SPI Bus are ready for a communication
	if (!prepare_SPI()) {
		return false;
	}

	// Define the commands to send to Flash, in order to perform a Read
	uint8_t command[] = {
		OP_READ_DATA,				// Read operation opCode
		(uint8_t)(address >> 16),	// MSB of the Flash' 24-bit address
		(uint8_t)(address >> 8),	// Byte 1 of the Flash' 24-bit address
		(uint8_t)address,			// LSB of the Flash' 24-bit address
		0							// Dummy byte, used only in Fast Read mode
	};

	// If the SPI frequency is higher than a datsheet threashold the 
	// Fast Read operation is needed instead of the normal Read
	size_t command_bytes = sizeof(command) - 1;
	if (W25Q32_FLASH_MAX_SCK_KHZ > W25Q32_READ_MAX_SCK_KHZ) {
		command[0] = OP_FAST_READ;

		// Fast read needs one dummy byte after the address
		command_bytes++;
	}

	// Send the Command for the Read operation
	SPI_send(flash_device, command, command_bytes);

	// Receive all the data to be read from Flash via SPI
	// Use the auto function so the Bus is relased automatically when the 
	// SPI communication ends
	SPI_DMA_receive_auto(flash_device, buffer, length_bytes);
	
	return true;
}


bool W25Q32_transfer_busy(void) {
	if (!initialized) {
		Error_Handler();
	}
	return SPI_DMA_busy(flash_device);
}

bool W25Q32_program(uint32_t address, const void* buffer, size_t length_bytes) {
	if (	!initialized														||	// The flash must be initialized
			powered_down														||	// The flash must be awake
			buffer == NULL														||	// A source buffer is required
			length_bytes == 0													||	// The write must contain at least one byte
			length_bytes > (W25Q32_PAGE_BYTES - address % W25Q32_PAGE_BYTES)	||	// The write must stay within one page
			!check_address(address, length_bytes)) {								// The entire write must fit in the flash
		Error_Handler();
	}

	// Check if the Flash and SPI Bus are ready for a communication
	if (!prepare_SPI()) {
		return false;
	}

	// Prepare the command for the Flash "Page Program"
	const uint8_t command_enableWrite = OP_WRITE_ENABLE;
	const uint8_t command_program[] = {
		OP_PAGE_PROGRAM,			// Page Program opcode
		(uint8_t)(address >> 16),	// MSB of the Flash's 24-bit address to be written
		(uint8_t)(address >> 8),	// Middle byte of the Flash's 24-bit address to be written
		(uint8_t)address			// LSB of the Flash's 24-bit address to be written
	};

	// Send the Write Enable Commands via SPI
	SPI_send(flash_device, &command_enableWrite, sizeof(command_enableWrite));
	SPI_deselect(flash_device);
	delay_nops(cs_high_nops);

	// Start the Program command
	if (!SPI_select(flash_device)) {
		return false;
	}
	SPI_send(flash_device, command_program, sizeof(command_program));
	
	// Send the bytes to be written to the Flash
	SPI_DMA_send_auto(flash_device, buffer, length_bytes);
	return true;
}

bool W25Q32_erase(W25Q32_erase_type_t type, uint32_t address) {
	if (	!initialized				||	// The flash must be initialized
			powered_down				||	// The flash must be awake
			type >= W25Q32_ERASE_COUNT) {	// The erase type must be valid
		Error_Handler();
	}

	uint8_t opcode;		// Define the opCode for each erase type
	size_t erase_bytes;	// Define the number of bytes to erase (in order to check if the erase excedes the Flash max address)
	switch (type) {
		case W25Q32_ERASE_SECTOR:
			opcode = OP_SECTOR_ERASE;
			erase_bytes = W25Q32_FLASH_SECTOR_BYTES;
			break;
		case W25Q32_ERASE_BLOCK_32K:
			opcode = OP_BLOCK_ERASE_32K;
			erase_bytes = W25Q32_BLOCK_32K_BYTES;
			break;
		case W25Q32_ERASE_BLOCK_64K:
			opcode = OP_BLOCK_ERASE_64K;
			erase_bytes = W25Q32_BLOCK_64K_BYTES;
			break;
		case W25Q32_ERASE_CHIP:
			opcode = OP_CHIP_ERASE;
			erase_bytes = 0;
			break;
		default:
			Error_Handler();
			return false;
	}

	// Check if the sector to be erased is completely inside the Flash address space
	if (erase_bytes != 0) {
		if (	(address % erase_bytes) != 0			||	// Check that address match the erase alignement
				!check_address(address, erase_bytes)) {		// The entire erase must fit in the flash
			Error_Handler();
		}
	}

	// Check if the Flash and SPI Bus are ready for a communication
	if (!prepare_SPI()) {
		return false;
	}

	// Define the command to send to the Flash to perform erase
	const uint8_t command_enableWrite = OP_WRITE_ENABLE;
	const uint8_t command_erase[] = {
		opcode,						// Erase opcode
		(uint8_t)(address >> 16),	// MSB of the 24-bit address
		(uint8_t)(address >> 8),	// Middle byte of the 24-bit address
		(uint8_t)address			// LSB of the 24-bit address
	};
	size_t command_bytes = 1;
	if (erase_bytes != 0) {
		command_bytes = sizeof(command_erase);
	}

	// Send the Enable Write command
	SPI_send(flash_device, &command_enableWrite, 1);
	SPI_deselect(flash_device);
	delay_nops(cs_high_nops);

	// Send the erase command to the flash!
	if (!SPI_select(flash_device)) {
		return false;
	}
	SPI_send(flash_device, command_erase, command_bytes);
	SPI_deselect(flash_device);
	return true;
}

bool W25Q32_sleep(void) {
	if (	!initialized	||	// The flash must be initialized
			powered_down) {		// The flash must be awake
		Error_Handler();
	}
	
	// Check if the Flash and SPI Bus are ready for a communication
	if (!prepare_SPI()) {
		return false;
	}

	// Send the power down command
	const uint8_t opcode = OP_POWER_DOWN;
	SPI_send		(flash_device, &opcode, 1);
	SPI_deselect	(flash_device);

	// Allow the chip to enter power-down before the next command
	delay_us(SLEEP_DELAY_US);
	powered_down = true;
	return true;
}

bool W25Q32_wakeUp(void) {
	if (	!initialized	||	// The flash must be initialized
			!powered_down) {	// The flash must be sleeping
		Error_Handler();
	}

	// Check if the SPI is busy communicating via DMA
	if (SPI_DMA_busy(flash_device)) {
		return false;
	}

	// In the case the SPI is not communicating, check if the Flash can claim the SPI Bus
	if (!SPI_select(flash_device)) {
		return false;
	}

	// Send the power up command
	const uint8_t opcode = OP_RELEASE_POWER_DOWN;
	SPI_send (flash_device, &opcode, 1);
	SPI_deselect(flash_device);

	// Allow the chip to leave power-down before the next command
	delay_us(WAKE_DELAY_US);
	powered_down = false;
	return true;
}
