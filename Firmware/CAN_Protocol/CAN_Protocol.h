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
#define CAN_PROTOCOL_ID_HUMAN_CALIB			0x120	// Human Side to Road Side
#define CAN_PROTOCOL_ID_ROAD_CALIB			0x130	// Road Side to Human Side
#define CAN_PROTOCOL_ID_HUMAN_SET_CALIB		0x140	// Human Side to Road Side
#define CAN_PROTOCOL_ID_HUMAN_SETTINGS			0x150	// Human Side to Road Side
#define CAN_PROTOCOL_ID_HUMAN_CALIB_SETTINGS	0x151	// Human Side to Road Side

// =========================================================================
// ---------------------------- MESSAGE PAYLOADS ---------------------------
// =========================================================================

// Draft wire layout: signed 16-bit integers use two's complement, all 16-bit fields are little-endian
// Steering request: bytes 0-1 target angle, byte 2 bit 0 request valid
// Road feedback: bytes 0-1 actual angle, bytes 2-3 speed,
// byte 4 bit 0 actuator fault, bit 1 interlock ok, bit 2 speed valid,
// bit 3 need calib, bit 4 position valid, bit 5 need settings, bit 6 motor supply low,
// bytes 5-6 motor supply in decivolts
// Human calib: byte 0 bit 0 is calib active, bit 1 request step RX, bit 2 request step LX,
// bit 3 is zero confirmed, bit 4 start steer sweep
// Road calib: byte 0 bit 0 is calib, bit 1 is zero confirmed, bit 2 steer sweep active,
// bit 3 step confirmed, bytes 1-2 position ADC, bytes 3-4 zero ADC
// Human set calib: bytes 0-1 zero ADC
// Human settings: bit 0-9 P, bit 10-23 I, bit 24-29 D, bit 30-36 derivative window,
// bit 37-48 current limit in mA, bit 49-56 motor supply minimum in decivolts
// Human calib settings: bytes 0-1 max road angle, bytes 2-3 step duration in ms
// Send reserved flag bits as zero and ignore them on reception
#define CAN_PROTOCOL_STEERING_REQUEST_BYTES		3
#define CAN_PROTOCOL_ROAD_FEEDBACK_BYTES			7
#define CAN_PROTOCOL_HUMAN_CALIB_BYTES				1
#define CAN_PROTOCOL_ROAD_CALIB_BYTES				5
#define CAN_PROTOCOL_HUMAN_SET_CALIB_BYTES			2
#define CAN_PROTOCOL_HUMAN_SETTINGS_BYTES			8
#define CAN_PROTOCOL_HUMAN_CALIB_SETTINGS_BYTES	4

#define CAN_PROTOCOL_MAX_FIELDS			10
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
	bool		actuator_fault;			// Road Side cannot follow the request
	bool		interlock_ok;			// Interlock closed
	bool		speed_valid;			// Vehicle speed reading valid
	bool		need_calib;				// Road Side has no valid calibration
	bool		position_valid;			// Road Side position reading is plausible
	bool		need_settings;			// Road Side has no valid settings yet
	bool		motor_supply_low;		// Motor supply below threshold
	uint16_t	motor_voltage_decivolt;	// Motor supply in tenths of a volt
} CAN_Protocol_RoadFeedbackData;

typedef struct {
	bool	is_calib_active;		// Human Side requests calibration mode
	bool	request_step_rx;		// Move one step to the right
	bool	request_step_lx;		// Move one step to the left
	bool	is_zero_confirmed;		// Current position becomes the zero
	bool	start_steer_sweep;		// Start the automatic side-to-side test
} CAN_Protocol_HumanCalibData;

typedef struct {
	bool		is_calib;			// Road Side is in calibration mode
	bool		is_zero_confirmed;	// Zero confirmation acknowledged
	bool		steer_sweep_active;	// Automatic side-to-side test is running
	bool		step_confirmed;		// Step request acknowledged
	uint16_t	position_adc;		// Raw position potentiometer ADC value
	uint16_t	zero_adc;			// Raw zero potentiometer ADC value
} CAN_Protocol_RoadCalibData;

typedef struct {
	uint16_t	zero_adc;			// Raw zero potentiometer ADC value
} CAN_Protocol_HumanSetCalibData;

typedef struct {
	uint16_t	p;						// Motor control P gain
	uint16_t	i;						// Motor control I gain
	uint8_t		d;						// Motor control D gain
	uint8_t		window;					// Derivative moving average samples
	uint16_t	current_limit_mA;		// DRV8874 current limit in mA
	uint8_t		supply_min_decivolt;	// Motor supply minimum in tenths of a volt
} CAN_Protocol_HumanSettingsData;

typedef struct {
	uint16_t	max_road_deci_deg;		// Maximum road wheel angle in tenths of a degree
	uint16_t	step_duration_ms;		// Calibration step duration in ms
} CAN_Protocol_HumanCalibSettingsData;

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

// Static metadata of a standard ID, NULL when the ID is not defined
const CAN_Protocol_MessageMetadata* CAN_Protocol_MessageDefinition(uint32_t id);

// Decode a frame into typed data
// Return false when the frame id, format or length does not match the message
bool CAN_Protocol_DecodeRoadFeedback     (const CAN_Frame* frame, CAN_Protocol_RoadFeedbackData* data);
bool CAN_Protocol_DecodeRoadCalib        (const CAN_Frame* frame, CAN_Protocol_RoadCalibData* data);
bool CAN_Protocol_DecodeSteeringRequest  (const CAN_Frame* frame, CAN_Protocol_SteeringRequestData* data);
bool CAN_Protocol_DecodeHumanCalib       (const CAN_Frame* frame, CAN_Protocol_HumanCalibData* data);
bool CAN_Protocol_DecodeHumanSetCalib    (const CAN_Frame* frame, CAN_Protocol_HumanSetCalibData* data);
bool CAN_Protocol_DecodeHumanSettings    (const CAN_Frame* frame, CAN_Protocol_HumanSettingsData* data);
bool CAN_Protocol_DecodeHumanCalibSettings(const CAN_Frame* frame, CAN_Protocol_HumanCalibSettingsData* data);

// Encode typed data into a frame ready for CAN_Send
void CAN_Protocol_EncodeSteeringRequest  (const CAN_Protocol_SteeringRequestData* data, CAN_Frame* frame);
void CAN_Protocol_EncodeRoadFeedback     (const CAN_Protocol_RoadFeedbackData* data, CAN_Frame* frame);
void CAN_Protocol_EncodeHumanCalib       (const CAN_Protocol_HumanCalibData* data, CAN_Frame* frame);
void CAN_Protocol_EncodeRoadCalib        (const CAN_Protocol_RoadCalibData* data, CAN_Frame* frame);
void CAN_Protocol_EncodeHumanSetCalib    (const CAN_Protocol_HumanSetCalibData* data, CAN_Frame* frame);
void CAN_Protocol_EncodeHumanSettings    (const CAN_Protocol_HumanSettingsData* data, CAN_Frame* frame);
void CAN_Protocol_EncodeHumanCalibSettings(const CAN_Protocol_HumanCalibSettingsData* data, CAN_Frame* frame);

// Decode every field into raw values, used by the CAN page to show any known message
// Return false when the payload length does not match the message
bool CAN_Protocol_DecodeFields(const CAN_Protocol_MessageMetadata* def, const uint8_t* payload,
		size_t length_bytes, uint32_t values[CAN_PROTOCOL_MAX_FIELDS]);

// Signed value of a raw field, resolving two's complement when required
int32_t CAN_Protocol_FieldValueInt(const CAN_Protocol_FieldMetadata* field, uint32_t raw);

#endif
