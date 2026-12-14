#include "CAN_Protocol.h"

#include <string.h>

_Noreturn void Error_Handler(void);

enum {
	STEERING_TARGET_ANGLE,
	STEERING_REQUEST_VALID,
	STEERING_FIELD_COUNT
};

enum {
	ROAD_ACTUAL_ANGLE,
	ROAD_VEHICLE_SPEED,
	ROAD_ACTUATOR_READY,
	ROAD_FIELD_COUNT
};

static const CAN_Protocol_MessageMetadata messages[] = {
	{
		.id = CAN_PROTOCOL_ID_STEERING_REQUEST,
		.name = "Steering request",
		.length_bytes = CAN_PROTOCOL_STEERING_REQUEST_BYTES,
		.field_count = STEERING_FIELD_COUNT,
		.fields = {
			[STEERING_TARGET_ANGLE] = {
				.name = "Target angle",
				.unit = "deg",
				.start_bit = 0,
				.bit_width = 16,
				.is_signed = true,
				.decimal_places = 1
			},
			[STEERING_REQUEST_VALID] = {
				.name = "Request valid",
				.start_bit = 16,
				.bit_width = 1
			}
		}
	},
	{
		.id = CAN_PROTOCOL_ID_ROAD_FEEDBACK,
		.name = "Road feedback",
		.length_bytes = CAN_PROTOCOL_ROAD_FEEDBACK_BYTES,
		.field_count = ROAD_FIELD_COUNT,
		.fields = {
			[ROAD_ACTUAL_ANGLE] = {
				.name = "Actual angle",
				.unit = "deg",
				.start_bit = 0,
				.bit_width = 16,
				.is_signed = true,
				.decimal_places = 1
			},
			[ROAD_VEHICLE_SPEED] = {
				.name = "Simulated speed",
				.unit = "km/h",
				.start_bit = 16,
				.bit_width = 16
			},
			[ROAD_ACTUATOR_READY] = {
				.name = "Actuator ready",
				.start_bit = 32,
				.bit_width = 1
			}
		}
	}
};

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static uint32_t field_mask(uint8_t bit_width) {
	return UINT32_MAX >> (32 - bit_width);
}

static int32_t field_signed(const CAN_Protocol_FieldMetadata* field, uint32_t raw) {
	raw &= field_mask(field->bit_width);
	if (!field->is_signed) {
		return (int32_t)raw;
	}

	uint32_t sign_bit = (uint32_t)1 << (field->bit_width - 1);
	if ((raw & sign_bit) != 0) {
		raw |= ~field_mask(field->bit_width);
	}
	return (int32_t)raw;
}

static const CAN_Protocol_MessageMetadata* find_message(uint32_t id) {
	for (size_t i = 0; i < sizeof(messages) / sizeof(messages[0]); i++) {
		if (messages[i].id == id) {
			return &messages[i];
		}
	}
	return NULL;
}

static bool frame_matches(const CAN_Frame* frame, const CAN_Protocol_MessageMetadata* def) {
	if (	frame->id != def->id						||	// Require the message id
			frame->is_isExtended						||	// Require a standard id
			frame->length_bytes != def->length_bytes) {		// Require the message length
		return false;
	}
	return true;
}

static bool decode_fields(const CAN_Protocol_MessageMetadata* def, const uint8_t* payload,
		size_t length_bytes, uint32_t* values) {
	if (length_bytes != def->length_bytes) {
		return false;
	}

	uint64_t packed = 0;
	for (size_t i = 0; i < length_bytes; i++) {
		packed |= (uint64_t)payload[i] << (8 * i);
	}

	for (uint8_t i = 0; i < def->field_count; i++) {
		const CAN_Protocol_FieldMetadata* field = &def->fields[i];
		values[i] = (uint32_t)(packed >> field->start_bit) & field_mask(field->bit_width);
	}
	return true;
}

// Write the field values into the payload, clearing the reserved bits
static void encode_fields(const CAN_Protocol_MessageMetadata* def, const uint32_t* values,
		uint8_t* payload) {
	uint64_t packed = 0;
	for (uint8_t i = 0; i < def->field_count; i++) {
		const CAN_Protocol_FieldMetadata* field = &def->fields[i];
		packed |= (uint64_t)(values[i] & field_mask(field->bit_width)) << field->start_bit;
	}

	memset(payload, 0, CAN_PROTOCOL_MAX_PAYLOAD_BYTES);
	for (uint8_t i = 0; i < def->length_bytes; i++) {
		payload[i] = (uint8_t)(packed >> (8 * i));
	}
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

const CAN_Protocol_MessageMetadata* CAN_Protocol_MessageDefinition(uint32_t id) {
	return find_message(id);
}

bool CAN_Protocol_DecodeRoadFeedback(const CAN_Frame* frame, CAN_Protocol_RoadFeedbackData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_ROAD_FEEDBACK);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->actual_angle_deci_deg = (int16_t)field_signed(&def->fields[ROAD_ACTUAL_ANGLE],
			values[ROAD_ACTUAL_ANGLE]);
	data->vehicle_speed_kmh = (uint16_t)values[ROAD_VEHICLE_SPEED];
	data->actuator_ready = values[ROAD_ACTUATOR_READY] != 0;
	return true;
}

bool CAN_Protocol_DecodeSteeringRequest(const CAN_Frame* frame, CAN_Protocol_SteeringRequestData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_STEERING_REQUEST);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->target_angle_deci_deg = (int16_t)field_signed(&def->fields[STEERING_TARGET_ANGLE],
			values[STEERING_TARGET_ANGLE]);
	data->request_valid = values[STEERING_REQUEST_VALID] != 0;
	return true;
}

void CAN_Protocol_EncodeSteeringRequest(const CAN_Protocol_SteeringRequestData* data, CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_STEERING_REQUEST);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[STEERING_TARGET_ANGLE] = (uint32_t)(int32_t)data->target_angle_deci_deg & 0xFFFF;
	values[STEERING_REQUEST_VALID] = data->request_valid;

	frame->id = def->id;
	frame->is_isExtended = false;
	frame->length_bytes = def->length_bytes;
	encode_fields(def, values, frame->data);
}

bool CAN_Protocol_DecodeFields(const CAN_Protocol_MessageMetadata* def, const uint8_t* payload,
		size_t length_bytes, uint32_t values[CAN_PROTOCOL_MAX_FIELDS]) {
	if (def == NULL || payload == NULL || values == NULL) {
		Error_Handler();
	}

	return decode_fields(def, payload, length_bytes, values);
}

int32_t CAN_Protocol_FieldValueInt(const CAN_Protocol_FieldMetadata* field, uint32_t raw) {
	if (field == NULL) {
		Error_Handler();
	}

	return field_signed(field, raw);
}
