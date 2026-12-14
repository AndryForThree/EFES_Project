// EFES CAN protocol library
// Author: Andrea Viola
// Include this header in both firmware projects for shared CAN message IDs
// Decode frames into typed data, encode typed data into frames

#ifndef CAN_PROTOCOL_H
#define CAN_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "CAN.h"

// =========================================================================
// ---------------------------- CAN MESSAGE IDS ----------------------------
// =========================================================================

// Proposed standard 11-bit IDs for Classic CAN data frames
#define CAN_PROTOCOL_ID_STEERING_REQUEST	0x100	// Human Side to Road Side
#define CAN_PROTOCOL_ID_ROAD_FEEDBACK		0x110	// Road Side to Human Side

// =========================================================================
// ---------------------------- MESSAGE PAYLOADS ---------------------------
// =========================================================================

// Draft wire layout: signed 16-bit integers use two's complement, all 16-bit fields are little-endian
// Steering request: bytes 0-1 target angle, byte 2 bit 0 request valid
// Road feedback: bytes 0-1 actual angle, bytes 2-3 speed, byte 4 bit 0 actuator ready
// Send reserved flag bits as zero and ignore them on reception
#define CAN_PROTOCOL_STEERING_REQUEST_BYTES	3
#define CAN_PROTOCOL_ROAD_FEEDBACK_BYTES		5

#define CAN_PROTOCOL_MAX_FIELDS			8
#define CAN_PROTOCOL_MAX_PAYLOAD_BYTES	8

// Bit 0 is the least significant bit of payload byte 0
typedef struct {
	const char*	name;			// Display label
	const char*	unit;			// Display unit, or NULL for a unitless field
	uint8_t		start_bit;		// First bit in the payload
	uint8_t		bit_width;		// Number of bits occupied in the payload
	bool		is_signed;		// Interpret the raw bits as two's complement
	uint8_t		decimal_places;	// Display scale as a power of ten
} CAN_Protocol_FieldMetadata;

typedef struct {
	uint16_t					id;				// Standard CAN ID
	const char*					name;			// Message label
	uint8_t						length_bytes;	// Payload length
	uint8_t						field_count;	// Number of fields in display order
	CAN_Protocol_FieldMetadata	fields[CAN_PROTOCOL_MAX_FIELDS];	// Layout in display order
} CAN_Protocol_MessageMetadata;

// Typed data of a message, with signs already resolved for application use
typedef struct {
	int16_t		target_angle_deci_deg;	// Tenths of a degree, positive is right
	bool		request_valid;
} CAN_Protocol_SteeringRequestData;

typedef struct {
	int16_t		actual_angle_deci_deg;	// Tenths of a degree, positive is right
	uint16_t	vehicle_speed_kmh;
	bool		actuator_ready;
} CAN_Protocol_RoadFeedbackData;

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

// Static metadata of a standard ID, NULL when the ID is not defined
const CAN_Protocol_MessageMetadata* CAN_Protocol_MessageDefinition(uint32_t id);

// Decode a frame into typed data
// Return false when the frame id, format or length does not match the message
bool CAN_Protocol_DecodeRoadFeedback   (const CAN_Frame* frame, CAN_Protocol_RoadFeedbackData* data);
bool CAN_Protocol_DecodeSteeringRequest(const CAN_Frame* frame, CAN_Protocol_SteeringRequestData* data);

// Encode typed data into a frame ready for CAN_Send
void CAN_Protocol_EncodeSteeringRequest(const CAN_Protocol_SteeringRequestData* data, CAN_Frame* frame);

// Decode every field into raw values, used by the CAN page to show any known message
// Return false when the payload length does not match the message
bool CAN_Protocol_DecodeFields(const CAN_Protocol_MessageMetadata* def, const uint8_t* payload,
		size_t length_bytes, uint32_t values[CAN_PROTOCOL_MAX_FIELDS]);

// Signed value of a raw field, resolving two's complement when required
int32_t CAN_Protocol_FieldValueInt(const CAN_Protocol_FieldMetadata* field, uint32_t raw);

#endif
