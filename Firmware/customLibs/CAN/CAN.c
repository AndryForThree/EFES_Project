#include "CAN.h"
#include "main.h"

#include <string.h>

// Debug only: inject fixed frames so the CAN page can be tested without a bus
#ifndef CAN_SIMULATE
#define CAN_SIMULATE	1
#endif

_Noreturn void Error_Handler(void);

typedef enum {
	CAN_RX_OK,
	CAN_RX_EMPTY,
	CAN_RX_UNSUPPORTED
} CAN_RxResult;

#define CAN_HAL_RX_MAX_DATA_BYTES	64
#define CAN_STATE_IRQS	(FDCAN_IT_ERROR_WARNING | FDCAN_IT_ERROR_PASSIVE | FDCAN_IT_BUS_OFF)
#define CAN_ERROR_IRQS	(FDCAN_IT_ARB_PROTOCOL_ERROR | CAN_STATE_IRQS)	// Mask to identify all Errors that can trigger a CAN Interrupt
#define CAN_RX_IRQS		FDCAN_IT_RX_FIFO0_NEW_MESSAGE						// Mask for a new frame in RX FIFO 0
#define CAN_ALL_IRQS	(CAN_ERROR_IRQS | CAN_RX_IRQS)

static volatile CAN_ErrorCounts	error_counts;	// Counters of errors detected by the CAN Periph. 
static volatile CAN_BusState	bus_state;		// Current CAN Bus state (maintained by CAN IRq, together with Error Counters)
static volatile bool			rx_pending;		// A new frame waits in RX FIFO 0
static bool						initialized;	// CAN_Init completed and the bus is running
static FDCAN_HandleTypeDef*		can_instance;	// Handle stored by CAN_Init for the polling API
static CAN_Message				messages[CAN_MESSAGE_CAPACITY];	// Last frame for each identifier

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static CAN_RxResult CAN_TryReceive(FDCAN_HandleTypeDef* fdcan, CAN_Frame* frame) {
	if (	fdcan == NULL										||	// Require a HAL handle
			fdcan->Instance != CAN_INSTANCE						||	// Require the configured peripheral
			frame == NULL										||	// Require storage for the received frame
			HAL_FDCAN_GetState(fdcan) != HAL_FDCAN_STATE_BUSY	||	// Require a running controller
			bus_state == CAN_BUS_UNAVAILABLE) {						// Require a successful CAN_Init call
		Error_Handler();
	}

	// Return immediately when RX FIFO 0 has no complete frame
	if (HAL_FDCAN_GetRxFifoFillLevel(fdcan, FDCAN_RX_FIFO0) == 0) {
		return CAN_RX_EMPTY;
	}

	// Read one frame from RX FIFO
	FDCAN_RxHeaderTypeDef header;
	uint8_t data[CAN_HAL_RX_MAX_DATA_BYTES];
	if (HAL_FDCAN_GetRxMessage(fdcan, FDCAN_RX_FIFO0, &header, data) != HAL_OK) {
		Error_Handler();	// Only a stopped controller or an empty FIFO reaches this
	}

	// Accept only Classic CAN data frames
	if (header.FDFormat != FDCAN_CLASSIC_CAN || header.RxFrameType != FDCAN_DATA_FRAME) {
		return CAN_RX_UNSUPPORTED;
	}

	// Classic CAN Data Length values of 8 or higher represent 8 payload bytes
	uint32_t dlc = header.DataLength;
	if (dlc > FDCAN_DLC_BYTES_8) {
		dlc = FDCAN_DLC_BYTES_8;
	}

	// Save the frame header and payload
	frame->id				= header.Identifier;
	frame->is_isExtended	= (header.IdType == FDCAN_EXTENDED_ID);
	frame->length_bytes		= (uint8_t)dlc;
	
	// Copy the payload and leave unused bytes at zero
	memset(frame->data, 0, sizeof(frame->data));
	memcpy(frame->data, data, frame->length_bytes);

	return CAN_RX_OK;
}

static CAN_Message* find_message(uint32_t id, bool is_extended) {
	for (uint8_t i = 0; i < CAN_MESSAGE_CAPACITY; i++) {
		if (	messages[i].seen									&&	// Slot in use
				messages[i].frame.id == id						&&	// Same identifier
				messages[i].frame.is_isExtended == is_extended) {	// Same format
			return &messages[i];
		}
	}
	return NULL;
}

static CAN_Message* free_message(void) {
	for (uint8_t i = 0; i < CAN_MESSAGE_CAPACITY; i++) {
		if (!messages[i].seen) {
			return &messages[i];
		}
	}
	return NULL;
}

// Least recently seen message, replaced when every slot is used
static CAN_Message* oldest_message(void) {
	CAN_Message* oldest = &messages[0];
	for (uint8_t i = 1; i < CAN_MESSAGE_CAPACITY; i++) {
		// Signed difference tolerates the tick wrap
		if ((int32_t)(messages[i].last_ms - oldest->last_ms) < 0) {
			oldest = &messages[i];
		}
	}
	return oldest;
}

static void record_frame(const CAN_Frame* frame, bool is_tx) {
	CAN_Message* message = find_message(frame->id, frame->is_isExtended);
	if (message == NULL) {
		message = free_message();
	}
	if (message == NULL) {
		message = oldest_message();
		message->count = 0;	// Reset the evicted slot before reuse
	}

	message->frame		= *frame;
	message->last_ms	= HAL_GetTick();
	message->count++;
	message->seen		= true;
	message->is_tx		= is_tx;
	message->isRead		= false;
}

static CAN_BusState bus_state_from_status(const FDCAN_ProtocolStatusTypeDef* status) {
	if (status->BusOff != 0) {
		return CAN_BUS_OFF;
	}
	if (status->ErrorPassive != 0) {
		return CAN_BUS_ERROR_PASSIVE;
	}
	if (status->Warning != 0) {
		return CAN_BUS_WARNING;
	}

	return CAN_BUS_ERROR_ACTIVE;
}

static void count_error(volatile CAN_ErrorCounts* errors, uint32_t last_error) {
	volatile uint32_t* count;

	switch (last_error) {
	case FDCAN_PROTOCOL_ERROR_STUFF:
		count = &errors->stuff;
		break;
	case FDCAN_PROTOCOL_ERROR_FORM:
		count = &errors->form;
		break;
	case FDCAN_PROTOCOL_ERROR_ACK:
		count = &errors->ack;
		break;
	case FDCAN_PROTOCOL_ERROR_BIT1:
		count = &errors->bit_recessive;
		break;
	case FDCAN_PROTOCOL_ERROR_BIT0:
		count = &errors->bit_dominant;
		break;
	case FDCAN_PROTOCOL_ERROR_CRC:
		count = &errors->crc;
		break;
	default:
		count = &errors->unclassified;
		break;
	}

	if (*count < UINT32_MAX) {
		(*count)++;
	}
}

static uint32_t id_mask(bool is_isExtended) {
	if (is_isExtended) {
		return CAN_EXT_ID_MASK;
	}

	return CAN_STD_ID_MASK;
}

// =========================================================================
// ------------------------------ SIMULATION -------------------------------
// =========================================================================

#if CAN_SIMULATE
static void simulate_frame(uint32_t id, const uint8_t* data, uint8_t length_bytes, bool is_tx) {
	CAN_Frame frame;
	frame.id = id;
	frame.is_isExtended = false;
	frame.length_bytes = length_bytes;
	memset(frame.data, 0, sizeof(frame.data));
	memcpy(frame.data, data, length_bytes);
	record_frame(&frame, is_tx);
}

// Road feedback at 100 Hz, plus one unknown id every 250 ms for the CAN page
#define CAN_SIMULATE_PERIOD_MS			10
#define CAN_SIMULATE_UNKNOWN_PERIOD_MS	250

static void simulate_rx(void) {
	static uint32_t next_ms;
	static uint32_t unknown_next_ms;
	static uint8_t tick;

	const uint32_t now = HAL_GetTick();
	if ((int32_t)(now - next_ms) < 0) {
		return;
	}
	next_ms = now + CAN_SIMULATE_PERIOD_MS;
	tick++;

	int16_t angle = (int16_t)(tick * 7 % 200) - 100;
	uint16_t speed = 30 + tick % 50;
	// bit 0 actuator fault, bit 1 interlock OK, bit 2 speed valid, bit 4 position valid
	// byte 5-6: motor voltage in decivolt (12.0 V)
	uint16_t motor_decivolt = 120;
	uint8_t road[7] = {
		(uint8_t)(angle & 0xFF), (uint8_t)((angle >> 8) & 0xFF),
		(uint8_t)(speed & 0xFF), (uint8_t)((speed >> 8) & 0xFF),
		0x16,
		(uint8_t)(motor_decivolt & 0xFF), (uint8_t)((motor_decivolt >> 8) & 0xFF)
	};
	simulate_frame(0x110, road, sizeof(road), false);

	if ((int32_t)(now - unknown_next_ms) >= 0) {
		unknown_next_ms = now + CAN_SIMULATE_UNKNOWN_PERIOD_MS;
		uint8_t unknown[8] = { 0xDE, 0xAD, 0xBE, 0xEF, tick, 0x02, 0x03, 0x04 };
		simulate_frame(0x2A5, unknown, sizeof(unknown), false);
	}
}
#endif

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void CAN_Init(FDCAN_HandleTypeDef* fdcan) {
	initialized = false;

	if (	fdcan == NULL										||	// Require a HAL handle
			fdcan->Instance != CAN_INSTANCE						||	// Require fdcan handle is a handle for a CAN Peripheral
			HAL_FDCAN_GetState(fdcan) != HAL_FDCAN_STATE_READY	||	// Require a CubeMX-initialized controller before start
			fdcan->Init.FrameFormat != FDCAN_FRAME_CLASSIC)		{	// Require Classic CAN mode	
		Error_Handler();
	}


	// Take the transceiver out of standby before the bus starts
	HAL_GPIO_WritePin(CAN_STANDBY_GPIO_PORT, CAN_STANDBY_PIN, CAN_STANDBY_ACTIVE);

	// Keep the handle for the polling API and start from an empty identifier table
	can_instance = fdcan;
	memset(messages, 0, sizeof(messages));

	// Apply the CAN Filter so that ALL CAN Frames are saved in the RX FIFO, and no Frame is
	// discarded, for both Standard and Extended IDs
	// Remote Frames (basically frames with no payload sent to request a response from another 
	// CAN Node, are rejected, because this project won't use them)
	if (HAL_FDCAN_ConfigGlobalFilter(fdcan, FDCAN_ACCEPT_IN_RX_FIFO0, FDCAN_ACCEPT_IN_RX_FIFO0,
			FDCAN_REJECT_REMOTE, FDCAN_REJECT_REMOTE) != HAL_OK) {
		Error_Handler();
	}

	// Initialize the error counters to all 0's
	error_counts.stuff 			= 0;
	error_counts.form 			= 0;
	error_counts.ack 			= 0;
	error_counts.bit_recessive 	= 0;
	error_counts.bit_dominant 	= 0;
	error_counts.crc 			= 0;
	error_counts.unclassified 	= 0;
	rx_pending					= false;

	// The STM32G4 HAL returns HAL_OK after reading the protocol status
	FDCAN_ProtocolStatusTypeDef status;
	(void)HAL_FDCAN_GetProtocolStatus(fdcan, &status);
	bus_state = bus_state_from_status(&status);			// Save the initial bus state

	// Enable FDCAN interrupts for error counting, bus state and RX wake
	__HAL_FDCAN_CLEAR_FLAG(fdcan, CAN_ALL_IRQS);	// Clear previous Interrupt flags
	if (HAL_FDCAN_ActivateNotification(fdcan, CAN_ALL_IRQS, 0) != HAL_OK) {
		Error_Handler();
	}

	// Start the CAN (after this, the CAN Periph can transmit and recieve signals)
	if (HAL_FDCAN_Start(fdcan) != HAL_OK) {
		Error_Handler();
	}

	initialized = true;
}

CAN_TxResult CAN_Send(const CAN_Frame* frame) {
	if (	!initialized										||	// Require a successful CAN_Init call
			frame == NULL										||	// Require a frame to send
			frame->length_bytes > CAN_MAX_DATA_BYTES			||	// Check the Classic CAN payload limit
			frame->id > id_mask(frame->is_isExtended)) {				// Require an ID that fits the selected format
		Error_Handler();
	}

	// Check if the BUS is active
	if (bus_state == CAN_BUS_OFF) {
		return CAN_TX_BUS_OFF;
	}

	// Check if the TX FIFO can contan the new frame
	if (HAL_FDCAN_GetTxFifoFreeLevel(can_instance) == 0) {
		return CAN_TX_FULL;
	}

	// Select the identifier format for this frame
	FDCAN_TxHeaderTypeDef header;
	header.Identifier = frame->id;
	if (frame->is_isExtended) {
		header.IdType = FDCAN_EXTENDED_ID;
	} else {
		header.IdType = FDCAN_STANDARD_ID;
	}
	header.TxFrameType = FDCAN_DATA_FRAME;

	// Define the length of the Payload (DLC is the length when I use 0 byte payload)
	header.DataLength = FDCAN_DLC_BYTES_0 + frame->length_bytes;

	// Use a Classic CAN frame at the nominal bit rate
	header.ErrorStateIndicator	= FDCAN_ESI_ACTIVE;		
	header.BitRateSwitch		= FDCAN_BRS_OFF;		
	header.FDFormat				= FDCAN_CLASSIC_CAN;	// Send a Classic CAN frame with up to 8 payload bytes

	// Disable transmit event records, so the message marker is unused
	header.TxEventFifoControl	= FDCAN_NO_TX_EVENTS;
	header.MessageMarker		= 0;

	// Copy the frame into a payload of MAX_CAN_BYTES. This is done because HAL expects
	// a vector with those dimensions
	uint8_t data[CAN_MAX_DATA_BYTES] = {0};
	memcpy(data, frame->data, frame->length_bytes);

	// Add message to the CAN TX FIFO
	if (HAL_FDCAN_AddMessageToTxFifoQ(can_instance, &header, data) != HAL_OK) {
		return CAN_TX_HAL_ERROR;
	}

	// The controller accepted the frame for transmission
	record_frame(frame, true);
	return CAN_TX_QUEUED;
}

CAN_BusState CAN_GetBusState(void) {
	if (!initialized) {
		Error_Handler();
	}

	return bus_state;
}

// Copy every error counter, used by the CAN page detail
void CAN_getErrors(CAN_ErrorCounts* errors) {
	if (errors == NULL) {
		Error_Handler();
	}

	errors->stuff = error_counts.stuff;
	errors->form = error_counts.form;
	errors->ack = error_counts.ack;
	errors->bit_recessive = error_counts.bit_recessive;
	errors->bit_dominant = error_counts.bit_dominant;
	errors->crc = error_counts.crc;
	errors->unclassified = error_counts.unclassified;
}

// Sum of every error counter, shown in the CAN status row
uint32_t CAN_GetErrorTotal(void) {
	uint64_t total = (uint64_t)error_counts.stuff
			+ error_counts.form
			+ error_counts.ack
			+ error_counts.bit_recessive
			+ error_counts.bit_dominant
			+ error_counts.crc
			+ error_counts.unclassified;

	if (total > UINT32_MAX) {
		return UINT32_MAX;
	}
	return (uint32_t)total;
}

void CAN_handleIrq(FDCAN_HandleTypeDef* fdcan) {
	if (	fdcan == NULL						||	// Require a HAL handle
			fdcan->Instance != CAN_INSTANCE) {		// Require the configured peripheral
		Error_Handler();
	}

	// Read only the interrupt flags enabled by CAN_Init
	uint32_t pending = __HAL_FDCAN_GET_FLAG(fdcan, CAN_ALL_IRQS);
	if (pending == 0) {
		return;
	}

	// Clear the observed flags so new events can trigger another interrupt
	__HAL_FDCAN_CLEAR_FLAG(fdcan, pending);

	// A new frame only wakes the reader, which drains the FIFO from main
	if ((pending & CAN_RX_IRQS) != 0) {
		rx_pending = true;
	}

	if ((pending & CAN_ERROR_IRQS) == 0) {
		return;
	}

	// Read the bus state and the last error code
	FDCAN_ProtocolStatusTypeDef status;
	(void)HAL_FDCAN_GetProtocolStatus(fdcan, &status);

	// Convert the bus state into the enum type defined in this library for clarity
	bus_state = bus_state_from_status(&status);

	// Count protocol errors ONLY IF there was a Protocol Error
	if ((pending & FDCAN_IT_ARB_PROTOCOL_ERROR) != 0) {
		count_error(&error_counts, status.LastErrorCode);
	}
}

void CAN_Process(void) {
#if CAN_SIMULATE
	simulate_rx();
#endif

	if (!initialized) {
		Error_Handler();
	}

	// RX messages will be handled, so no more left
	// This is set before the actual FIFO drainage, to avoid races with the interrupt
	rx_pending = false;

	// Read frames from the CAN RX FIFO
	CAN_Frame frame;
	CAN_RxResult result;
	while ((result = CAN_TryReceive(can_instance, &frame)) != CAN_RX_EMPTY) {
		if (result == CAN_RX_OK) {
			// Save the frame in the vector of frames
			record_frame(&frame, false);
		}
	}
}

bool CAN_NeedsProcess(void) {
	return rx_pending;
}

void CAN_Messages(const CAN_Message** table) {
	if (table == NULL) {
		Error_Handler();
	}

	*table = messages;
}

// Protocol messages use standard ids, so the lookup rejects extended frames
bool CAN_TakeUpdated(uint32_t id, CAN_Message* message) {
	if (message == NULL) {
		Error_Handler();
	}

	CAN_Message* found = find_message(id, false);
	if (found == NULL || found->isRead) {
		return false;
	}

	*message = *found;
	found->isRead = true;
	return true;
}
