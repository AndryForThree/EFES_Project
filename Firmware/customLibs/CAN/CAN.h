// STM32G4 Classic CAN library
// Author: Andrea Viola
// Configure FDCAN in CubeMX, then use this library to exchange raw data frames

#ifndef STM32G4_CAN_H
#define STM32G4_CAN_H

#include <stdbool.h>
#include <stdint.h>

#include "stm32g4xx_hal.h"

// Select the FDCAN instance used by this build
#define CAN_INSTANCE FDCAN1

// Transceiver standby pin, kept active after init
// The CubeMX pin label CAN_Standby selects the pin for the current board
#define CAN_STANDBY_GPIO_PORT	CAN_Standby_GPIO_Port
#define CAN_STANDBY_PIN			CAN_Standby_Pin
#define CAN_STANDBY_ACTIVE		GPIO_PIN_RESET

#define CAN_MAX_DATA_BYTES	8
#define CAN_STD_ID_MASK		0x7FF		// CAN Message ID of 11 Bits
#define CAN_EXT_ID_MASK		0x1FFFFFFF	// Can Me

// Data structure that definies a CAN Frame (basically a single CAN Message)
typedef struct {
	uint32_t	id;							// ID of the Frame
	bool		is_isExtended;				// Does the ID have the Standard or Extended number of bits
	uint8_t		length_bytes;				// Number of bytes in the message payload
	uint8_t		data[CAN_MAX_DATA_BYTES];	// Data bytes contained in the CAN Frame
} CAN_Frame;

// Number of identifiers tracked at the same time
#define CAN_MESSAGE_CAPACITY	8

// Last frame seen for one identifier, with the timing data readers need
typedef struct {
	CAN_Frame	frame;		// Last received or transmitted frame
	uint32_t	last_ms;	// Tick of the last frame
	uint32_t	count;		// Frames seen for this identifier
	bool		seen;		// Slot holds a frame
	bool		is_tx;		// Last frame was transmitted
	bool		isRead;		// Frame already read by the application
} CAN_Message;

typedef enum {
	CAN_TX_QUEUED,
	CAN_TX_FULL,
	CAN_TX_BUS_OFF,
	CAN_TX_HAL_ERROR
} CAN_TxResult;

typedef enum {
	CAN_BUS_UNAVAILABLE,
	CAN_BUS_ERROR_ACTIVE,
	CAN_BUS_WARNING,
	CAN_BUS_ERROR_PASSIVE,
	CAN_BUS_OFF
} CAN_BusState;

// Possible errors the CAN peripheral can detect on the bus
typedef struct {
	uint32_t	stuff;			// Invalid bit stuffing sequence
	uint32_t	form;			// Invalid bit in a fixed-format field
	uint32_t	ack;			// No ACK detected for a transmitted frame
	uint32_t	bit_recessive;	// Sent a recessive bit and read back a dominant bit
	uint32_t	bit_dominant;	// Sent a dominant bit and read back a recessive bit
	uint32_t	crc;			// Received CRC differs from the computed CRC
	uint32_t	unclassified;	// Protocol error interrupt with no specific error code
} CAN_ErrorCounts;

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void				CAN_Init		(FDCAN_HandleTypeDef* fdcan);
CAN_TxResult		CAN_Send		(const CAN_Frame* frame);
CAN_BusState		CAN_GetBusState	(void);
void				CAN_getErrors	(CAN_ErrorCounts* errors);
uint32_t			CAN_GetErrorTotal(void);

void				CAN_Process			(void);
bool				CAN_NeedsProcess	(void);
void				CAN_Messages		(const CAN_Message** messages);
bool				CAN_TakeUpdated		(uint32_t id, CAN_Message* message);
void				CAN_handleIrq		(FDCAN_HandleTypeDef* fdcan);

#endif
