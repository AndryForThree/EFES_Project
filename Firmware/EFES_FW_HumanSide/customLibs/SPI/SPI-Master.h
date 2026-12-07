// ====================================================================================
// STM32G4 register-level SPI master library
// Author: Andrea Viola
// ------------------------------------------------------------------------------------
// This library controls the SPI Peripherals of a STM32G4 uC as Master, in a 
// multi-slave SPI circuit. The multi-Master functionalities of STM32G4's SPI 
// Periph. are not implemented by this library. This library takes also care 
// of the GPIO handling of SPI's nCS pins for all SPI Slaves.
// 
// Transfers can use a simple polling mechanism, which is implemented with blocking
// functions, or DMA, which is implemented with non-blocking functions.
// If the DMA method is used, the "busy" function must be used to asses if the 
// SPI transfer finished, and so other SPI requests can be issued.
// 
// Select and Deselect functions MUST be used by Devices (SPI Slaves) to claim 
// exclusivity of the communication with the SPI Master. No pre-emptive mechanism 
// is in place, so Devices MUST voluntarly deselect in order to allow communication
// of other devices on the same SPI bus
// ====================================================================================

#ifndef SPI_MASTER_H
#define SPI_MASTER_H

#include <stdbool.h>
#include <stddef.h>
#include "stm32g431xx.h"

// Maximum number of devices per SPI peripheral
#define SPI_DEVICE_CAPACITY 4

typedef struct SPI_Device SPI_Device;

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================

// CPOL sets the clock idle level, CPHA selects the sampling edge
void 		SPI_init			(SPI_TypeDef* spi, bool cpol, bool cpha, bool lsb_first);

// nCS MUST be configured as a GPIO output
// ncs_pin is a GPIO pin mask and max_sck_khz is the device maximum clock in kHz. 
// The SPI Master library will use the SPI prescaler to get the greatest SPI
// actual frequency <= max_sck_khz 
SPI_Device* SPI_device_create	(SPI_TypeDef* spi, GPIO_TypeDef* ncs_port, uint16_t ncs_pin, uint32_t max_sck_khz);

// Select two distinct DMA channels and forward both IRQs to SPI_DMA_IRQHandler
void 		SPI_device_setup_dma(SPI_Device* device, DMA_Channel_TypeDef* rx_channel, DMA_Channel_TypeDef* tx_channel);

// =========================================================================
// ---------------------------- DEVICE SELECTION ---------------------------
// =========================================================================
// Function for Devices (SPI Slaves) to claim the exclusivity of the 
// communication with the SPI Master
// Returns true for the device already selected and false if another device owns the bus
bool	SPI_select	(const SPI_Device* device);
void	SPI_deselect(const SPI_Device* device);

// =========================================================================
// ----------------------- POLLING SPI COMMUNICATION -----------------------
// =========================================================================

// Select the device first, a NULL TX sends 0xFF and a NULL RX discards data
// Returns false if the device is not selected
void	SPI_transfer(const SPI_Device* device, const uint8_t* tx, uint8_t* rx, size_t length_bytes);
void	SPI_send	(const SPI_Device* device, const uint8_t* tx, size_t length_bytes);
void	SPI_receive	(const SPI_Device* device, uint8_t* rx, size_t length_bytes);

// Select or reuse the current selection, then deselect when the transfer finishes
// Returns false if another device owns the bus
bool	SPI_transfer_auto(const SPI_Device* device, const uint8_t* tx, uint8_t* rx, size_t length_bytes);
bool	SPI_send_auto	(const SPI_Device* device, const uint8_t* tx, size_t length_bytes);
bool	SPI_receive_auto(const SPI_Device* device, uint8_t* rx, size_t length_bytes);

// =========================================================================
// ------------------------- DMA SPI COMMUNICATION -------------------------
// =========================================================================

// Select the device first and keep the buffers valid until SPI_DMA_busy is false
// A NULL TX sends 0xFF and a NULL RX discards data
// Returns false if the device is not selected
void	SPI_DMA_transfer(SPI_Device* device, const uint8_t* tx_buffer, uint8_t* rx_buffer, size_t length_bytes);
void	SPI_DMA_send	(SPI_Device* device, const uint8_t* tx, size_t length_bytes);
void	SPI_DMA_receive	(SPI_Device* device, uint8_t* rx, size_t length_bytes);

// Select or reuse the current selection and release CS on completion
// Keep the buffers valid until SPI_DMA_busy is false
// Returns false if another device owns the bus
bool	SPI_DMA_transfer_auto(SPI_Device* device, const uint8_t* tx, uint8_t* rx, size_t length_bytes);
bool	SPI_DMA_send_auto	(SPI_Device* device, const uint8_t* tx, size_t length_bytes);
bool	SPI_DMA_receive_auto(SPI_Device* device, uint8_t* rx, size_t length_bytes);

// Returns true while DMA or SPI is still busy
bool	SPI_DMA_busy	(const SPI_Device* device);

// =========================================================================
// ----------------------------- DMA INTERRUPT -----------------------------
// =========================================================================
// Interrupt used by the DMA Transfer function, in order to allow a complete in-backgro0und
// execution of the SPI communication
// Call from the IRQ handler for each DMA channel used by the device
void	SPI_DMA_IRQHandler(DMA_Channel_TypeDef* channel);


#endif
