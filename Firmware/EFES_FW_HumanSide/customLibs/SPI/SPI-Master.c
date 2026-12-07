#include "SPI-Master.h"
#include "main.h"
#include "stm32g4xx_ll_dma.h"

#define SPI_DUMMY_TX_BYTE 0xFF
#define SPI_BUS_COUNT 3

// Prototypes of functions defined in other libraries
_Noreturn void	Error_Handler	(void);
uint32_t		lock			(void);
void			unlock			(uint32_t mask);

typedef struct {
	uint8_t* rx_buffer;
	const uint8_t* tx_buffer;
	size_t remaining_bytes;
	bool rx_done;
	bool tx_done;
	bool deselect_on_complete;
	uint8_t dummy_tx; // Generate clock when only receiving
	uint8_t discard_rx; // Drain the RX FIFO when only sending
} SPI_DMA_State;

typedef struct SPI_Bus SPI_Bus;

// Strcuture that contains all the informations about SPI Devices connected to 
// each SPI Bus!
struct SPI_Device {
	SPI_Bus*		bus;		// Bus this device is connected to
	GPIO_TypeDef*	nCS_port;	// GPIO port of the nCS pin connected to this slave SPI Device
	uint16_t		nCS_pin;	// GPIO pin of the nCS pin connected to this slave SPI Device
	uint8_t			prescaler;	// Selected SPI peripheral for this slave SPI Device (selects the SPI frequency)

	// DMA Peripheral used by this slave SPI Device (NULL if DMA is not used)
	DMA_Channel_TypeDef* rx_dma;	// DMA channel used for SPI RX
	DMA_Channel_TypeDef* tx_dma;	// DMA channel used for SPI TX
	SPI_DMA_State dma;
};

// Strcut to define the nCS pin used to select the SPI Slave the SPI 
// peripheral is communicating right now
struct SPI_Bus {
	SPI_TypeDef*		spi;							// Pointer to SPI Peripheral
	bool				initialized;					// Is the bus Initialized?
	SPI_Device*			selected_device;				// SPI device that, right now, is communicating on the SPI Bus
	size_t				device_count;					// Number of initialized Devices for this Bus
	SPI_Device 			devices[SPI_DEVICE_CAPACITY];	// Initialized Devices for this Bus
};

// Each available Peripheral can be selected individually (basically each
// SPI can communicate with independent slaves)
static SPI_Bus spi_buses[SPI_BUS_COUNT];

static size_t spi_index(SPI_TypeDef* spi) {
	if (spi == SPI1) {
		return 0;
	} else if (spi == SPI2) {
		return 1;
	} else if (spi == SPI3) {
		return 2;
	}

	return SPI_BUS_COUNT;
}

static bool is_spi_valid(SPI_TypeDef* spi) {
	return spi_index(spi) < SPI_BUS_COUNT;
}

static SPI_Device* find_device(const SPI_Device* device) {
	// Match a registered slot before reading through the handle
	for (size_t bus_index = 0; bus_index < SPI_BUS_COUNT; bus_index++) {
		SPI_Bus* bus = &spi_buses[bus_index];
		for (size_t i = 0; i < bus->device_count; i++) {
			if (device == &bus->devices[i]) {
				return &bus->devices[i];
			}
		}
	}

	return NULL;
}

static bool is_device_valid(const SPI_Device* device) {
	return find_device(device) != NULL;
}

static bool is_device_selected(const SPI_Device* device) {
	// Compare handles before reading any device fields
	for (size_t i = 0; i < SPI_BUS_COUNT; i++) {
		if (spi_buses[i].selected_device == device) {
			return true;
		}
	}

	return false;
}

static uint32_t read_spi_clock_khz(SPI_TypeDef* spi) {
	// SPI1 uses APB2 and SPI2 or SPI3 use APB1
	uint32_t apb_shift = 8; // PPRE1
	if (spi == SPI1) {
		apb_shift = 11; // PPRE2
	}

	uint32_t apb_prescaler = (RCC->CFGR >> apb_shift) & 0x07;
	uint32_t clock_hz = SystemCoreClock >> APBPrescTable[apb_prescaler];
	if (clock_hz == 0) {
		Error_Handler();
	}

	// Round up to keep the calculated SCK within the device limit
	return ((clock_hz - 1) / 1000) + 1;
}

static uint8_t calculate_prescaler(uint32_t clock_khz, uint32_t max_sck_khz) {
	// Prescaler must have only 3 bits
	for (uint8_t prescaler = 0; prescaler < 8; prescaler++) {
		uint32_t divisor = 2 << prescaler;
		// Compare before dividing so rounding cannot exceed the target
		if (clock_khz <= (uint64_t)max_sck_khz * divisor) {
			return prescaler;
		}
	}

	Error_Handler();
}

void SPI_init(SPI_TypeDef* spi, bool cpol, bool cpha, bool lsb_first) {

	// Sanity and Validity checks on input parameters
	// If SPI peripheral is not recognised, generate a Fatal Error
	if (!is_spi_valid(spi)) { // SPI must be a valid pointer
		Error_Handler();
	}

	// Enable the clock for the SPI peripheral that is being initialized
	volatile uint32_t*	clock_enable;
	volatile uint32_t*	reset;
	uint32_t			clock_mask;
	if (spi == SPI1) {
		clock_enable	= &RCC->APB2ENR;
		reset			= &RCC->APB2RSTR;
		clock_mask		= 1 << 12;
	} else if (spi == SPI2) {
		clock_enable 	= &RCC->APB1ENR1;
		reset			= &RCC->APB1RSTR1;
		clock_mask		= 1 << 14;
	} else {
		clock_enable	= &RCC->APB1ENR1;
		reset			= &RCC->APB1RSTR1;
		clock_mask		= 1 << 15;
	}

	// Protect the bus state and RCC registers during initialization
	uint32_t mask = lock();
	SPI_Bus* bus = &spi_buses[spi_index(spi)];
	if (bus->selected_device != NULL) {
		Error_Handler();
	}

	// Abilitate the SPI periheral clock
	*clock_enable	|= clock_mask;		
	
	// Useless read, to give time to the peripheral clock to be actually active
	// This is specified in the datasheet, in RCC section 
	// This can also be a delay, but because only 2 clock cycles are needed to guaratee
	// the datasheet timing, the useless read method is simpler!!
	(void)*clock_enable;				
	
	// Toggle reset to guarantee the reset state of the Peripheral 
	// Useful because the SPI_init function can be called multiple times and still have a
	// deterministic behavior
	*reset			|= clock_mask;
	*reset			&= ~clock_mask;

	// Configure the SPI as Master (assuming only one master on the system, and so only Slaves connected
	// in the SPI bus). Full-Duplex communication is chosen by register default. CRC is not used in the communication
	const uint8_t prescaler = 7; // Use the slowest divisor until a device is selected
	spi->CR1 =	(1 << 9)					|	// NSS value (used in multi-master archietectures) is taken from the SSI bit (bit 8 of the SPIx_CR1)
				(1 << 8)					|	// Set the NSS to 1 --> This SPI Master knows it can stay in control of the bus
				(lsb_first << 7)			|	// Set if the communications send LSB first (or MSB first)
				(prescaler << 3)			|	// Set the SPI prescaler (divisor is 2^(prescaler + 1))
				(1 << 2)					|	// Set SPI Peripheral as SPI Master
				(cpol << 1)					|	// Set CPOL
				(cpha << 0);					// Set CPHA

	// Configure SPI to hande 8-bit frames, with the bit RXNE being the flag that indicates a complete
	// frame (8-bit) is received and stored in RX FIFO
	spi->CR2 =	(0x7 << 8)	|	// DS:		Set 8-bit frames (DS is frame size - 1)	
				(1 << 12);		// FRXTH:	RXNE (Receive Not Empty) flag is set when one byte is in RX FIFO

	// No config is done for Interrupt, DMA and Chip Select Hardware. If needed, these functionalities
	// will be implemented in other functions of this library!

	// Enable the SPI Master Peripheral
	spi->CR1 |= (1 << 6); 
	bus->spi = spi;
	bus->initialized = true;
	unlock(mask);
}


SPI_Device* SPI_device_create(SPI_TypeDef* spi, GPIO_TypeDef* nCS_port, uint16_t nCS_pin, uint32_t max_sck_khz) {

	// Sanity check on SPI instance and the SPI chip select pin (nCS)
	if (	!is_spi_valid(spi)			||	// SPI must point to a SPI peripheral
			!IS_GPIO_ALL_INSTANCE(nCS_port)	||	// A GPIO port is required
			(nCS_pin == 0)				||	// A pin must be selected
			(max_sck_khz == 0)) {			// Maximum SCK must be positive
		Error_Handler();
	}

	// Retrive the SPI bus
	SPI_Bus* bus = &spi_buses[spi_index(spi)];

	// Add a Device to the SPI Device list in a Critical Section, inorder to avoid
	// possible conflits
	uint32_t mask = lock();
	if (	!bus->initialized						||		// SPI must be initialized
			(bus->device_count >= SPI_DEVICE_CAPACITY)) {	// The device pool must have a free slot
		Error_Handler();
	}

	SPI_Device* device		= &bus->devices[bus->device_count];
	device->nCS_port		= nCS_port;
	device->nCS_pin			= nCS_pin;
	device->prescaler		= calculate_prescaler(read_spi_clock_khz(spi), max_sck_khz);
	device->rx_dma			= NULL;
	device->tx_dma			= NULL;
	device->dma.dummy_tx	= SPI_DUMMY_TX_BYTE;
	device->dma.deselect_on_complete = false;
	device->bus				= bus;
	bus->device_count++;
	unlock(mask);

	return device;
}

void SPI_device_setup_dma(SPI_Device* device, DMA_Channel_TypeDef* rx_dma, DMA_Channel_TypeDef* tx_dma) {
	// Validate the device and its DMA configuration
	// Supply a valid DMA channel pair
	if (	!is_device_valid(device)		||	// Check if the Device is a registered device
			!IS_DMA_ALL_INSTANCE(rx_dma)	||	// DMA RX channel must be valid
			!IS_DMA_ALL_INSTANCE(tx_dma)	||	// DMA RX channel must be valid
			(rx_dma == tx_dma)) {				// DMA RX and TX need separate channels
		Error_Handler();
	}

	// Update the device configuration in Critical Section, so the device is 
	// updated atomically and stale data can not be used!
	uint32_t mask = lock();
	if (SPI_DMA_busy(device)) { // There MUST be NO active DMA transfer before updating DMA channels
		Error_Handler();
	}

	// Find the DMA peripheral (DMA1 or DMA2) used for the DMA TX and DMA RX
	DMA_TypeDef* rx_dma_periph = __LL_DMA_GET_INSTANCE(rx_dma);
	DMA_TypeDef* tx_dma_periph = __LL_DMA_GET_INSTANCE(tx_dma);

	// Abilitate the Clock for all Periph needed for DMA functionalities (from Reg. AHB1ENR of RCC)
	uint32_t clock_mask = (1 << 2);				// DMAMUX1EN: Enable for DMA MUX (block that directs DMA requests to other peripherals)

	if (	(rx_dma_periph == DMA1) ||			// DMA RX is implemented with DMA1 Periph. 
			(tx_dma_periph == DMA1)) {			// DMA TX is implemented with DMA1 Periph. 
		clock_mask |= 1 << 0; // DMA1EN: Enable Clock for DMA1 Periph.
	}
	
	if (	(rx_dma_periph == DMA2)	||			// DMA RX is implemented with DMA2 Periph.
			(tx_dma_periph == DMA2)) {			// DMA TX is implemented with DMA2 Periph.
		clock_mask |= 1 << 1; // DMA2EN: Enable Clock for DMA2 Periph.
	}

	RCC->AHB1ENR |= clock_mask;	// Actually abilitate the Clocks for the selected Periph.
	(void)RCC->AHB1ENR;			// Delay to give time to RCC to generate the requested clocks

	// Keep the DMA and SPI clocks running while the core sleeps
	RCC->AHB1SMENR |= clock_mask;
	if (device->bus->spi == SPI1) {
		RCC->APB2SMENR |= 1 << 12; // SPI1SMEN
	} else if (device->bus->spi == SPI2) {
		RCC->APB1SMENR1 |= 1 << 14; // SPI2SMEN
	} else {
		RCC->APB1SMENR1 |= 1 << 15; // SPI3SMEN
	}

	// Save the RX and TX DMAs in the Device data struct
	device->rx_dma	= rx_dma;
	device->tx_dma	= tx_dma;

	unlock(mask);
}


bool SPI_select(const SPI_Device* device) {
	// Check that the device bus is ready
	SPI_Device* registered_device = find_device(device);
	if (registered_device == NULL) { // A device handle is required
		Error_Handler();
	}

	// Execute the SPI peripheral selection in a Critical Section, because ONLY
	// ONE resource can claim the SPI at each time to avoi d conflicts!
	uint32_t mask = lock();
	
	// Get the selection strcut for the selected SPI peripheral
	SPI_Bus* bus = device->bus;

	// Check if the SPI peripheral was aready selected
	if (bus->selected_device != NULL) {
		// Check if the selected device is the device that is asking for selection 
		// (in this case selection process is succesfull)
		bool already_selected = (bus->selected_device == registered_device);
		
		unlock(mask);	// Finish the Critical Section
		return already_selected;
	}

	// Apply the device prescaler while SPI is disabled and nCS is high
	const uint32_t prescaler_mask = 0x07 << 3;
	const uint32_t prescaler_bits = device->prescaler << 3;
	if ((bus->spi->CR1 & prescaler_mask) != prescaler_bits) {
		bus->spi->CR1 &= ~(1U << 6);
		bus->spi->CR1 = (bus->spi->CR1 & ~prescaler_mask) | prescaler_bits;
		bus->spi->CR1 |= 1 << 6;
	}

	// If the SPI was not selected by another slave, select it!
	bus->selected_device	= registered_device;
	device->nCS_port->BSRR	= (uint32_t)device->nCS_pin << 16;	// Drive GPIO of nCS pin low (Slave is actually selected)
	
	unlock(mask);	// Finish the Critical Section
	return true;	// Inform the caller that it correctly selected the SPI peripheral
}


void SPI_deselect(const SPI_Device* device) {
	// Sanity check on the SPI instance
	if (!is_device_valid(device)) { // A device handle is required
		Error_Handler();
	}

	// Raise nCS before another caller can claim the bus
	uint32_t mask = lock();

	// Get the selection for the requested SPI peripheral
	SPI_Bus* bus = device->bus;

	// Check that the SPI peripheral is currently selected. If not repport a 
	// fatal error
	if (bus->selected_device != device || SPI_DMA_busy(device)) {
		Error_Handler();
	}

	// Deselect the SPI
	device->nCS_port->BSRR	= device->nCS_pin;	// Drive the nCS pin high
	bus->selected_device	= NULL;				// Release the SPI bus

	unlock(mask);	// Finish the Critical Section
}


void SPI_transfer(const SPI_Device* device, const uint8_t* tx_buffer, uint8_t* rx_buffer, size_t length_bytes) {
	// Sanity and Validity checks on input parameters
	if (	!is_device_valid(device)						||	// A device handle is required
			!is_device_selected(device) 					|| 	// The device must have claimed the bus
			((tx_buffer == NULL) && (rx_buffer == NULL))	||	// Check if the transfer is at least sending OR receiving 
			(length_bytes == 0)								||	// Transfer must contain data
			SPI_DMA_busy(device)							) {	// SPI must be free and not busy with other communications			
		Error_Handler();
	}

	SPI_TypeDef* spi = device->bus->spi;

	// Send and Receive SPI bytes one at a time
	// DR is used for both TX and RX FIFO (TX FIFO is accessed when writing
	// DR, RX FIFO is accessed when reading from DR)
	volatile uint8_t* data = (volatile uint8_t*)&spi->DR;
	for (size_t i = 0; i < length_bytes; i++) {
		// Busy wait for the TX FIFO to be able to accept a new byte (TXE bit on SR reg.), 
		// before writing on it!
		while ((spi->SR & (1 << 1)) == 0) {
		}
		
		// Write the new byte into the TX FIFO (DR Reg.)
		// If there are bytes to send from a TX buffer send them, in the other case,
		// just send a default message
		uint8_t TX_data = SPI_DUMMY_TX_BYTE;	// define the default TX message
		if (tx_buffer != NULL) {
			TX_data = tx_buffer[i];
		}
		*data = TX_data;


		if (rx_buffer != NULL) {
			// Wait for the Recive buffer to contain at least 1 byte (RXNE of Reg. SR goes
			// to 1 as soon as 1 byte is in RX FIFO, because we set this behavior in SPI_init)
			while ((spi->SR & SPI_SR_RXNE) == 0) {
			}

			// Read the RX Data onlly if there is a valid RX buffer where to store it!
			rx_buffer[i] = *data;
		} else {
			// Wait for the frame to finish, then discard any data received during the send
			while ((spi->SR & (SPI_SR_FTLVL | SPI_SR_BSY)) != 0) {
			}
			while ((spi->SR & SPI_SR_RXNE) != 0) {
				(void)*data;
			}
		}
	}

	// Wait for the bus to go idle before completing the commuication
	// For example the SPI can still Trasmitting data from the TX FIFO 
	// (because before we checked only the loading on the TX FIFO, not the
	// actual trasmission completion)
	while (	((spi->SR & (3 << 11))	!= 0) ||	// FTLVL:	Wait for the TX FIFO to be empty
			((spi->SR & (1 << 7))	!= 0)) {	// BSY:		Wait for the last frame to finish
	}
}

void SPI_send(const SPI_Device* device, const uint8_t* tx_buffer, size_t length_bytes) {
	SPI_transfer(device, tx_buffer, NULL, length_bytes);
}

void SPI_receive(const SPI_Device* device, uint8_t* rx_buffer, size_t length_bytes) {
	SPI_transfer(device, NULL, rx_buffer, length_bytes);
}

bool SPI_transfer_auto(const SPI_Device* device, const uint8_t* tx, uint8_t* rx, size_t length_bytes) {
	// Check if the Device can be selected
	if (!SPI_select(device)) {
		return false;
	}

	SPI_transfer(device, tx, rx, length_bytes);
	SPI_deselect(device);

	return true;
}

bool SPI_send_auto(const SPI_Device* device, const uint8_t* tx, size_t length_bytes) {
	return SPI_transfer_auto(device, tx, NULL, length_bytes);
}

bool SPI_receive_auto(const SPI_Device* device, uint8_t* rx, size_t length_bytes) {
	return SPI_transfer_auto(device, NULL, rx, length_bytes);
}

static void set_dma_request(DMA_TypeDef* controller, uint32_t channel, uint32_t request) {
	// Define the address offset to the base DMAMUX Channel register
	// The DMAMUX has 1 config register for EACH DMA Channel, because it must define the Triggers
	// for each DMA!!
	uint32_t mux_channel = channel;
	uint32_t overrun_bit = channel;
	if (controller == DMA2) {
		mux_channel += 8; // DMA2 starts at DMAMUX register slot 8 on STM32G431
		overrun_bit += 6;
	}

	(DMAMUX1_Channel0 + mux_channel)->CCR = request;
	DMAMUX1_ChannelStatus->CFR = 1 << overrun_bit;	// Delete the trigger Over-run flag (basically if a request was ignored) 
}

static void init_dma(const SPI_Device* device) {
	// Get the SPI Bus the device is connected to
	SPI_TypeDef*			spi 			= device->bus->spi;
	const SPI_DMA_State* 	dma				= &device->dma;
	DMA_TypeDef* 			rx_dma_periph	= __LL_DMA_GET_INSTANCE	(device->rx_dma);
	DMA_TypeDef* 			tx_dma_periph	= __LL_DMA_GET_INSTANCE	(device->tx_dma);
	uint32_t				rx_channel		= __LL_DMA_GET_CHANNEL	(device->rx_dma);
	uint32_t				tx_channel		= __LL_DMA_GET_CHANNEL	(device->tx_dma);

	
	// Configure the DMA Channels (first prepare the configuation masks, and then apply them
	// to the CCR reg of each DMA channel used)
	const uint32_t defaults = 
		LL_DMA_PERIPH_NOINCREMENT	|	// Do NOT increment the address value of th Periph. DMA is interfacing to (basically leave SPIx->DR always)
		LL_DMA_PDATAALIGN_BYTE		|	// Periph. Data are read one byte at each time by DMA
		LL_DMA_MDATAALIGN_BYTE		|	// 
		LL_DMA_MODE_NORMAL;				// DMA Stops when all the bytes in the programmed DMA Trasfer finsihes
	
	uint32_t rx_config = 
		defaults							| 	
		LL_DMA_DIRECTION_PERIPH_TO_MEMORY	| 	// DMA reads from Periph. (SPIx) and writes in Memory
		LL_DMA_PRIORITY_HIGH;					// Give priority to RX when both TX and RX use the same DMA periph. (SPI RX FIFO should be empied as soon as possibile to avoid data loss)
	
	uint32_t tx_config = 
		defaults 							| 
		LL_DMA_DIRECTION_MEMORY_TO_PERIPH	| 	// DMA reads from memory and writes in Periph. (SPIx)
		LL_DMA_PRIORITY_LOW;					// Give priority to RX when both TX and RX use the same DMA periph.
	
	// Def
	if (dma->rx_buffer == NULL) {
		rx_config |= LL_DMA_MEMORY_NOINCREMENT; 	// If the buffer is NULL (RX can be discarded), do not increment that address (all bytes must be discarded) 
	} else {
		rx_config |= LL_DMA_MEMORY_INCREMENT;		// Reuse the RX discard byte
	}

	if (dma->tx_buffer == NULL) {
		tx_config |= LL_DMA_MEMORY_NOINCREMENT;	// If the buffer is NULL (TX can be discarded), do not increment that address (all bytes must be discarded)
	} else {
		tx_config |= LL_DMA_MEMORY_INCREMENT;	// Reuse the dummy TX byte
	}

	device->rx_dma->CCR	= rx_config;	// Apply DMA config to RX DMA Channel
	device->tx_dma->CCR	= tx_config;	// Apply DMA config to TX DMA Channel

	// Save the SPI->DR register as the Periph. Target for the DMA RX Channel
	device->rx_dma->CPAR = (uintptr_t)&spi->DR;	
	device->tx_dma->CPAR = (uintptr_t)&spi->DR;	

	// Set the DMAMUX (peripheral that defines the triggers that abilitate a DMA trasfer
	// in each channel)
	// In the DMAMUX config register, SPI RX requests start at 10 and increase by 2 for each 
	// SPI peripheral, while the corresponding TX request is the next value
	const uint32_t rx_dmamux_trigger_config = 10 + 2 * spi_index(spi);
	set_dma_request (rx_dma_periph, rx_channel, rx_dmamux_trigger_config);
	set_dma_request (tx_dma_periph, tx_channel, rx_dmamux_trigger_config + 1);
}

static IRQn_Type dma_irq(DMA_TypeDef* controller, uint32_t channel) {
	static const IRQn_Type dma1_irqs[] = {
		DMA1_Channel1_IRQn,
		DMA1_Channel2_IRQn,
		DMA1_Channel3_IRQn,
		DMA1_Channel4_IRQn,
		DMA1_Channel5_IRQn,
		DMA1_Channel6_IRQn,
	};
	static const IRQn_Type dma2_irqs[] = {
		DMA2_Channel1_IRQn,
		DMA2_Channel2_IRQn,
		DMA2_Channel3_IRQn,
		DMA2_Channel4_IRQn,
		DMA2_Channel5_IRQn,
		DMA2_Channel6_IRQn,
	};

	if (controller == DMA1) {
		return dma1_irqs[channel];
	}
	return dma2_irqs[channel];
}



bool SPI_DMA_busy(const SPI_Device* device) {
	// Check if the device is valid and registered to at least one of the avaialable 
	// SPI Bus
	if (!is_device_valid(device)) {
		Error_Handler();
	}

	uint32_t mask = lock();

	const SPI_Bus* bus = device->bus;
	if (	(bus->selected_device != NULL)					&&	// A device has claimed the SPI bus
			(bus->selected_device->dma.remaining_bytes != 0)) {	// The DMA transfer still has bytes to move
		unlock(mask);
		return true;
	}

	bool busy = false;
	if (bus->selected_device != NULL) {
		// Check whether the SPI has free TX and RX FIFOs, and if the 
		// SPI is not Busy
		uint32_t status = bus->spi->SR;
		busy = ((status & (3 << 11))	!= 0) ||	// FTLVL: The TX FIFO still contains data
			   ((status & (1 << 7))		!= 0);		// BSY: The SPI is still shifting data
	}	
	unlock(mask);
	return busy;
}

static void start_dma_chunk(SPI_Device* device) {
	SPI_DMA_State*	dma				= &device->dma;
	DMA_TypeDef* 	rx_dma_periph	= __LL_DMA_GET_INSTANCE	(device->rx_dma);
	DMA_TypeDef* 	tx_dma_periph	= __LL_DMA_GET_INSTANCE	(device->tx_dma);
	uint32_t		rx_channel		= __LL_DMA_GET_CHANNEL	(device->rx_dma);
	uint32_t		tx_channel		= __LL_DMA_GET_CHANNEL	(device->tx_dma);
	
	// Split long transfers to fit the 16-bit DMA counter
	size_t chunk_bytes = dma->remaining_bytes;
	if (chunk_bytes > UINT16_MAX) {
		chunk_bytes = UINT16_MAX;
	}

	// Define the Memory Target Address used by the DMA
	uintptr_t rx_address;
	uintptr_t tx_address;
	if (dma->rx_buffer != NULL) {
		rx_address = (uintptr_t)dma->rx_buffer;
	} else {
		// If RX Buffer is NULL, (so the communication is only TX), the RX should be
		// discarded, and so I use a discard address that I have defined for each Device)
		rx_address = (uintptr_t)&dma->discard_rx;
	}

	if (dma->tx_buffer != NULL) {
		tx_address = (uintptr_t)dma->tx_buffer;
	} else {
		// If the TX Buffer is NULL, (so the communicarion is only RX), the TX should be
		// a dummy byte
		tx_address = (uintptr_t)&dma->dummy_tx;
	}

	// Reset completion for the new chunk
	dma->rx_done = false;
	dma->tx_done = false;

	// Clear old DMA flags so they are not used for the new chunk
	rx_dma_periph->IFCR	= 1 << (4 * rx_channel);
	tx_dma_periph->IFCR	= 1 << (4 * tx_channel);

	// Tell the DMA its target Memory Address
	device->rx_dma->CMAR = rx_address;
	device->tx_dma->CMAR = tx_address;

	// Set how many bytes each DMA channel moves in this chunk
	device->rx_dma->CNDTR = chunk_bytes;
	device->tx_dma->CNDTR = chunk_bytes;

	// Impose all memory access executed before this fuction must be completed before advancing
	// This is done because DMA works directly with memory, and so I need the memory itself to be
	// updated (THIS IS DONE BECAUSE CPU CORE AND DMA HAVE INDIPENDENT QUEUE FOR MEMORY REQUESTS
	// AND SO THE MEMORY ACCCESSES ARE NOT IN ORDER BETWEEN THE TWO!!!!)
	__DMB();

	// Find the Interrupt Handler associated with the DMA TX and RX channels
	IRQn_Type rx_dma_irq = dma_irq(rx_dma_periph, rx_channel);
	IRQn_Type tx_dma_irq = dma_irq(tx_dma_periph, tx_channel);
	
	// Enable the required DMA interrupts
	device->rx_dma->CCR |= 	(1 << 1) |		// TCIE: Interrupt when RX has received all bytes in the chunk (DMA trasnsmission completed)
						  	(1 << 3);		// TEIE: Interrupt if the RX DMA transfer fails
	device->tx_dma->CCR |= 	(1 << 1) |		// TCIE: Interrupt when TX has supplied all bytes in the chunk
							(1 << 3);		// TEIE: Interrupt if the TX DMA transfer fails

	NVIC_ClearPendingIRQ	(rx_dma_irq);	// Clear pending NVIC Interrupt requests for DMA RX channel
	NVIC_ClearPendingIRQ	(tx_dma_irq);	// Clear pending NVIC Interrupt requests for DMA TX channel
	NVIC_EnableIRQ			(rx_dma_irq);	// Enable NVIC Interrupt for DMA RX Channel
	NVIC_EnableIRQ			(tx_dma_irq);	// Enable NVIC Interrupt for DMA tX Channel

	device->rx_dma->CCR |= (1 << 0); 	// EN: Enable the RX DMA channel
	device->tx_dma->CCR |= (1 << 0); 	// EN: Enable the TX DMA channel
	
	device->bus->spi->CR2 |= 
		(1 << 0) 	|	// RXDMAEN: Enable SPI to generate DMA triggers when RX data is ready
		(1 << 1);		// TXDMAEN: Enable SPI to generate DMA triggers when TX has space
}

static void complete_dma_chunk(SPI_Device* selected_device) {
	SPI_DMA_State* dma = &selected_device->dma;

	// Stop SPI requests for DMA data and disable both DMA channels 
	// before reloading them
	selected_device->bus->spi->CR2 &= ~((1 << 0) | (1 << 1)); // RXDMAEN, TXDMAEN
	selected_device->tx_dma->CCR &= ~(1 << 0); // DMA EN for channel TX
	selected_device->rx_dma->CCR &= ~(1 << 0); // DMA EN for channel RX

	// Recalculate the size of the completed chunk using the same 16-bit limit as at startup
	size_t chunk_bytes = dma->remaining_bytes;
	if (chunk_bytes > UINT16_MAX) {
		chunk_bytes = UINT16_MAX;
	}

	// If the last chunk completed the SPI transmission, set the remaining bytes
	// to 0 and exit immediately
	if (dma->remaining_bytes == chunk_bytes) {
		dma->remaining_bytes = 0;
		if (dma->deselect_on_complete) {
			// Wait for the SPI to finish shifting the last frame before releasing CS
			SPI_TypeDef* spi = selected_device->bus->spi;
			while (	((spi->SR & (3 << 11)) != 0) ||	// FTLVL: The TX FIFO still contains data
					((spi->SR & (1 << 7)) != 0)) {	// BSY: The SPI is still shifting data
			}
			dma->deselect_on_complete = false;
			SPI_deselect(selected_device);
		}
		return;
	}

	// Update the pointer to Memory Buffer for the DMA (only if the pointer is valid)
	dma->remaining_bytes -= chunk_bytes;
	if (dma->rx_buffer != NULL) {
		dma->rx_buffer += chunk_bytes;
	}
	if (dma->tx_buffer != NULL) {
		dma->tx_buffer += chunk_bytes;
	}

	// Start again a new DMA Transmission, in order to transmit a new data chunk!
	start_dma_chunk(selected_device);
}

void SPI_DMA_IRQHandler(DMA_Channel_TypeDef* channel) {
	// Keep the RX and TX interrupts from updating the same transfer at the same time
	uint32_t mask = lock();

	// Find the active SPI transfer that uses the DMA Channel that raised the interrupt
	// Loop through all the SPI Bus available, and check if the active Device has these DMA
	// channels active!
	for (size_t i = 0; i < SPI_BUS_COUNT; i++) {
		SPI_Device* device = spi_buses[i].selected_device;	
		if (	device != NULL						&&	// A device has claimed the SPI bus
				device->dma.remaining_bytes != 0	&&	// The device has an active DMA transfer
					(channel == device->rx_dma 		||	// The interrupt came from the RX DMA channel
					channel == device->tx_dma)			// The interrupt came from the TX DMA channel
			) {
			DMA_TypeDef* dma_periph = __LL_DMA_GET_INSTANCE(channel);
			uint32_t dma_channel	= __LL_DMA_GET_CHANNEL(channel);
			uint32_t status = dma_periph->ISR >> (4 * dma_channel);

			// If the interrupt comes from error status (TEIF), or comes from an unknown source (so NOT 
			// from DMA completion) just generate a Fatal Error
			if (	((status & (1 << 3)) != 0) ||	// TEIF: A DMA read or write failed
					((status & (1 << 1)) == 0)) {	// TCIF: The interrupt arrived, but not for DMA completiob
				Error_Handler();
			}

			// Clear the TCIF interrupt flag
			dma_periph->IFCR = (1 << 1) << (4 * dma_channel);

			// Set the flag that remebers what DMA channel finished
			if (channel == device->rx_dma) {
				device->dma.rx_done = true;
			} else {
				device->dma.tx_done = true;
			}

			// If both the DMA TX and RX finished, the DMA chunk is completely transmitted
			// to/from SPI, so I 
			if (device->dma.rx_done && device->dma.tx_done) {
				complete_dma_chunk(device);
			}
			__DSB();
			break;
		}
	}
	unlock(mask);
}

void SPI_DMA_transfer(SPI_Device* device, const uint8_t* tx_buffer, uint8_t* rx_buffer, size_t length_bytes) {
	// Prevent DMA reconfiguration until the transfer has started
	uint32_t mask = lock();

	// Sanity and Validity checks on input parameters
	if (	!is_device_valid(device)						||	// A device handle is required
			!is_device_selected(device)						||	// The device must have claimed the bus
			((tx_buffer == NULL) && (rx_buffer == NULL))	||	// At least one of the RX and TX Buffers must be valid
			(length_bytes == 0)								||	// Transfer must contain data
			SPI_DMA_busy(device)							||	// The device must not be already SPI communicating via DMA
			(device->rx_dma == NULL)						||	// The device must have DMA already set up
			((device->rx_dma->CCR & (1 << 0)) != 0)			||	// DMA EN: RX DMA channel must be free (not alrady used/enabled)
			((device->tx_dma->CCR & (1 << 0)) != 0)) {
		unlock(mask);
		Error_Handler();
	}

	// Save informations about the DMA request, because the DMA works in blocks (chunks), and so 
	// it is possible that not 100% of the DMA request will be initialized immediately (Device
	// must remember informations to continue DMA communication when the Block is completed)
	device->dma.rx_buffer		= rx_buffer;	// Save the Target RX Buffer used by DMA
	device->dma.tx_buffer		= tx_buffer;	// Save the Target RX Buffer used by DMA
	device->dma.remaining_bytes	= length_bytes;	// Save the number of bytes of the communication
	init_dma		(device);
	start_dma_chunk	(device);
	unlock(mask);
}

void SPI_DMA_send(SPI_Device* device, const uint8_t* tx_buffer, size_t length_bytes) {
	SPI_DMA_transfer(device, tx_buffer, NULL, length_bytes);
}

void SPI_DMA_receive(SPI_Device* device, uint8_t* rx_buffer, size_t length_bytes) {
	SPI_DMA_transfer(device, NULL, rx_buffer, length_bytes);
}

bool SPI_DMA_transfer_auto(SPI_Device* device, const uint8_t* tx, uint8_t* rx, size_t length_bytes) {
	if (!SPI_select(device)) {
		return false;
	}

	// Keep the completion interrupt pending until the CS release is configured
	uint32_t mask = lock();
	SPI_DMA_transfer(device, tx, rx, length_bytes);
	device->dma.deselect_on_complete = true;

	unlock(mask);
	
	return true;
}

bool SPI_DMA_send_auto(SPI_Device* device, const uint8_t* tx, size_t length_bytes) {
	return SPI_DMA_transfer_auto(device, tx, NULL, length_bytes);
}

bool SPI_DMA_receive_auto(SPI_Device* device, uint8_t* rx, size_t length_bytes) {
	return SPI_DMA_transfer_auto(device, NULL, rx, length_bytes);
}

