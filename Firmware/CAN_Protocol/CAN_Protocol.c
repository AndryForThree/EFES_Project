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
	ROAD_ACTUATOR_FAULT,
	ROAD_INTERLOCK_OK,
	ROAD_SPEED_VALID,
	ROAD_NEED_CALIB,
	ROAD_POSITION_VALID,
	ROAD_NEED_SETTINGS,
	ROAD_MOTOR_SUPPLY_LOW,
	ROAD_MOTOR_VOLTAGE,
	ROAD_FIELD_COUNT
};

enum {
	HUMAN_CALIB_ACTIVE,
	HUMAN_CALIB_STEP_RX,
	HUMAN_CALIB_STEP_LX,
	HUMAN_CALIB_ZERO_CONFIRMED,
	HUMAN_CALIB_START_SWEEP,
	HUMAN_CALIB_FIELD_COUNT
};

enum {
	ROAD_CALIB_ACTIVE,
	ROAD_CALIB_ZERO_CONFIRMED,
	ROAD_CALIB_SWEEP_ACTIVE,
	ROAD_CALIB_STEP_CONFIRMED,
	ROAD_CALIB_POSITION,
	ROAD_CALIB_ZERO,
	ROAD_CALIB_FIELD_COUNT
};

enum {
	HUMAN_SET_CALIB_ZERO,
	HUMAN_SET_CALIB_FIELD_COUNT
};

enum {
	HUMAN_SETTINGS_P,
	HUMAN_SETTINGS_I,
	HUMAN_SETTINGS_D,
	HUMAN_SETTINGS_WINDOW,
	HUMAN_SETTINGS_CURRENT_LIMIT,
	HUMAN_SETTINGS_SUPPLY_MIN,
	HUMAN_SETTINGS_FIELD_COUNT
};

enum {
	HUMAN_CALIB_SETTINGS_MAX_ROAD,
	HUMAN_CALIB_SETTINGS_STEP_DURATION,
	HUMAN_CALIB_SETTINGS_FIELD_COUNT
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
			[ROAD_ACTUATOR_FAULT] = {
				.name = "Actuator fault",
				.start_bit = 32,
				.bit_width = 1
			},
			[ROAD_INTERLOCK_OK] = {
				.name = "Interlock OK",
				.start_bit = 33,
				.bit_width = 1
			},
			[ROAD_SPEED_VALID] = {
				.name = "Speed valid",
				.start_bit = 34,
				.bit_width = 1
			},
			[ROAD_NEED_CALIB] = {
				.name = "Need calib",
				.start_bit = 35,
				.bit_width = 1
			},
			[ROAD_POSITION_VALID] = {
				.name = "Position valid",
				.start_bit = 36,
				.bit_width = 1
			},
			[ROAD_NEED_SETTINGS] = {
				.name = "Need settings",
				.start_bit = 37,
				.bit_width = 1
			},
			[ROAD_MOTOR_SUPPLY_LOW] = {
				.name = "Motor supply low",
				.start_bit = 38,
				.bit_width = 1
			},
			[ROAD_MOTOR_VOLTAGE] = {
				.name = "Motor supply",
				.unit = "V",
				.start_bit = 40,
				.bit_width = 16,
				.decimal_places = 1
			}
		}
	},
	{
		.id = CAN_PROTOCOL_ID_HUMAN_CALIB,
		.name = "Human calib",
		.length_bytes = CAN_PROTOCOL_HUMAN_CALIB_BYTES,
		.field_count = HUMAN_CALIB_FIELD_COUNT,
		.fields = {
			[HUMAN_CALIB_ACTIVE] = {
				.name = "Calib active",
				.start_bit = 0,
				.bit_width = 1
			},
			[HUMAN_CALIB_STEP_RX] = {
				.name = "Step RX",
				.start_bit = 1,
				.bit_width = 1
			},
			[HUMAN_CALIB_STEP_LX] = {
				.name = "Step LX",
				.start_bit = 2,
				.bit_width = 1
			},
			[HUMAN_CALIB_ZERO_CONFIRMED] = {
				.name = "Zero confirmed",
				.start_bit = 3,
				.bit_width = 1
			},
			[HUMAN_CALIB_START_SWEEP] = {
				.name = "Start sweep",
				.start_bit = 4,
				.bit_width = 1
			}
		}
	},
	{
		.id = CAN_PROTOCOL_ID_ROAD_CALIB,
		.name = "Road calib",
		.length_bytes = CAN_PROTOCOL_ROAD_CALIB_BYTES,
		.field_count = ROAD_CALIB_FIELD_COUNT,
		.fields = {
			[ROAD_CALIB_ACTIVE] = {
				.name = "Calib active",
				.start_bit = 0,
				.bit_width = 1
			},
			[ROAD_CALIB_ZERO_CONFIRMED] = {
				.name = "Zero confirmed",
				.start_bit = 1,
				.bit_width = 1
			},
			[ROAD_CALIB_SWEEP_ACTIVE] = {
				.name = "Sweep active",
				.start_bit = 2,
				.bit_width = 1
			},
			[ROAD_CALIB_STEP_CONFIRMED] = {
				.name = "Step confirmed",
				.start_bit = 3,
				.bit_width = 1
			},
			[ROAD_CALIB_POSITION] = {
				.name = "Position ADC",
				.start_bit = 8,
				.bit_width = 16
			},
			[ROAD_CALIB_ZERO] = {
				.name = "Zero ADC",
				.start_bit = 24,
				.bit_width = 16
			}
		}
	},
	{
		.id = CAN_PROTOCOL_ID_HUMAN_SET_CALIB,
		.name = "Human set calib",
		.length_bytes = CAN_PROTOCOL_HUMAN_SET_CALIB_BYTES,
		.field_count = HUMAN_SET_CALIB_FIELD_COUNT,
		.fields = {
			[HUMAN_SET_CALIB_ZERO] = {
				.name = "Zero ADC",
				.start_bit = 0,
				.bit_width = 16
			}
		}
	},
	{
		.id = CAN_PROTOCOL_ID_HUMAN_SETTINGS,
		.name = "Human settings",
		.length_bytes = CAN_PROTOCOL_HUMAN_SETTINGS_BYTES,
		.field_count = HUMAN_SETTINGS_FIELD_COUNT,
		.fields = {
			[HUMAN_SETTINGS_P] = {
				.name = "P gain",
				.start_bit = 0,
				.bit_width = 10
			},
			[HUMAN_SETTINGS_I] = {
				.name = "I gain",
				.start_bit = 10,
				.bit_width = 14
			},
			[HUMAN_SETTINGS_D] = {
				.name = "D gain",
				.start_bit = 24,
				.bit_width = 6
			},
			[HUMAN_SETTINGS_WINDOW] = {
				.name = "D window",
				.start_bit = 30,
				.bit_width = 7
			},
			[HUMAN_SETTINGS_CURRENT_LIMIT] = {
				.name = "Current limit",
				.unit = "mA",
				.start_bit = 37,
				.bit_width = 12
			},
			[HUMAN_SETTINGS_SUPPLY_MIN] = {
				.name = "Motor supply min",
				.unit = "V",
				.start_bit = 49,
				.bit_width = 8,
				.decimal_places = 1
			}
		}
	},
	{
		.id = CAN_PROTOCOL_ID_HUMAN_CALIB_SETTINGS,
		.name = "Human calib settings",
		.length_bytes = CAN_PROTOCOL_HUMAN_CALIB_SETTINGS_BYTES,
		.field_count = HUMAN_CALIB_SETTINGS_FIELD_COUNT,
		.fields = {
			[HUMAN_CALIB_SETTINGS_MAX_ROAD] = {
				.name = "Max road angle",
				.unit = "deg",
				.start_bit = 0,
				.bit_width = 16,
				.decimal_places = 1
			},
			[HUMAN_CALIB_SETTINGS_STEP_DURATION] = {
				.name = "Step duration",
				.unit = "ms",
				.start_bit = 16,
				.bit_width = 16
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
	data->actuator_fault = values[ROAD_ACTUATOR_FAULT] != 0;
	data->interlock_ok = values[ROAD_INTERLOCK_OK] != 0;
	data->speed_valid = values[ROAD_SPEED_VALID] != 0;
	data->need_calib = values[ROAD_NEED_CALIB] != 0;
	data->position_valid = values[ROAD_POSITION_VALID] != 0;
	data->need_settings = values[ROAD_NEED_SETTINGS] != 0;
	data->motor_supply_low = values[ROAD_MOTOR_SUPPLY_LOW] != 0;
	data->motor_voltage_decivolt = (uint16_t)values[ROAD_MOTOR_VOLTAGE];
	return true;
}

bool CAN_Protocol_DecodeRoadCalib(const CAN_Frame* frame, CAN_Protocol_RoadCalibData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_ROAD_CALIB);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->is_calib = values[ROAD_CALIB_ACTIVE] != 0;
	data->is_zero_confirmed = values[ROAD_CALIB_ZERO_CONFIRMED] != 0;
	data->steer_sweep_active = values[ROAD_CALIB_SWEEP_ACTIVE] != 0;
	data->step_confirmed = values[ROAD_CALIB_STEP_CONFIRMED] != 0;
	data->position_adc = (uint16_t)values[ROAD_CALIB_POSITION];
	data->zero_adc = (uint16_t)values[ROAD_CALIB_ZERO];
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

void CAN_Protocol_EncodeHumanCalib(const CAN_Protocol_HumanCalibData* data, CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_CALIB);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[HUMAN_CALIB_ACTIVE] = data->is_calib_active;
	values[HUMAN_CALIB_STEP_RX] = data->request_step_rx;
	values[HUMAN_CALIB_STEP_LX] = data->request_step_lx;
	values[HUMAN_CALIB_ZERO_CONFIRMED] = data->is_zero_confirmed;
	values[HUMAN_CALIB_START_SWEEP] = data->start_steer_sweep;

	frame->id = def->id;
	frame->is_isExtended = false;
	frame->length_bytes = def->length_bytes;
	encode_fields(def, values, frame->data);
}

void CAN_Protocol_EncodeHumanSetCalib(const CAN_Protocol_HumanSetCalibData* data, CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_SET_CALIB);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[HUMAN_SET_CALIB_ZERO] = data->zero_adc;

	frame->id = def->id;
	frame->is_isExtended = false;
	frame->length_bytes = def->length_bytes;
	encode_fields(def, values, frame->data);
}

bool CAN_Protocol_DecodeHumanCalib(const CAN_Frame* frame, CAN_Protocol_HumanCalibData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_CALIB);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->is_calib_active = values[HUMAN_CALIB_ACTIVE] != 0;
	data->request_step_rx = values[HUMAN_CALIB_STEP_RX] != 0;
	data->request_step_lx = values[HUMAN_CALIB_STEP_LX] != 0;
	data->is_zero_confirmed = values[HUMAN_CALIB_ZERO_CONFIRMED] != 0;
	data->start_steer_sweep = values[HUMAN_CALIB_START_SWEEP] != 0;
	return true;
}

bool CAN_Protocol_DecodeHumanSetCalib(const CAN_Frame* frame, CAN_Protocol_HumanSetCalibData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_SET_CALIB);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->zero_adc = (uint16_t)values[HUMAN_SET_CALIB_ZERO];
	return true;
}

void CAN_Protocol_EncodeRoadFeedback(const CAN_Protocol_RoadFeedbackData* data, CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_ROAD_FEEDBACK);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[ROAD_ACTUAL_ANGLE] = (uint32_t)(int32_t)data->actual_angle_deci_deg & 0xFFFF;
	values[ROAD_VEHICLE_SPEED] = data->vehicle_speed_kmh;
	values[ROAD_ACTUATOR_FAULT] = data->actuator_fault;
	values[ROAD_INTERLOCK_OK] = data->interlock_ok;
	values[ROAD_SPEED_VALID] = data->speed_valid;
	values[ROAD_NEED_CALIB] = data->need_calib;
	values[ROAD_POSITION_VALID] = data->position_valid;
	values[ROAD_NEED_SETTINGS] = data->need_settings;
	values[ROAD_MOTOR_SUPPLY_LOW] = data->motor_supply_low;
	values[ROAD_MOTOR_VOLTAGE] = data->motor_voltage_decivolt;

	frame->id = def->id;
	frame->is_isExtended = false;
	frame->length_bytes = def->length_bytes;
	encode_fields(def, values, frame->data);
}

void CAN_Protocol_EncodeRoadCalib(const CAN_Protocol_RoadCalibData* data, CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_ROAD_CALIB);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[ROAD_CALIB_ACTIVE] = data->is_calib;
	values[ROAD_CALIB_ZERO_CONFIRMED] = data->is_zero_confirmed;
	values[ROAD_CALIB_SWEEP_ACTIVE] = data->steer_sweep_active;
	values[ROAD_CALIB_STEP_CONFIRMED] = data->step_confirmed;
	values[ROAD_CALIB_POSITION] = data->position_adc;
	values[ROAD_CALIB_ZERO] = data->zero_adc;

	frame->id = def->id;
	frame->is_isExtended = false;
	frame->length_bytes = def->length_bytes;
	encode_fields(def, values, frame->data);
}

bool CAN_Protocol_DecodeHumanSettings(const CAN_Frame* frame, CAN_Protocol_HumanSettingsData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_SETTINGS);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->p = (uint16_t)values[HUMAN_SETTINGS_P];
	data->i = (uint16_t)values[HUMAN_SETTINGS_I];
	data->d = (uint8_t)values[HUMAN_SETTINGS_D];
	data->window = (uint8_t)values[HUMAN_SETTINGS_WINDOW];
	data->current_limit_mA = (uint16_t)values[HUMAN_SETTINGS_CURRENT_LIMIT];
	data->supply_min_decivolt = (uint8_t)values[HUMAN_SETTINGS_SUPPLY_MIN];
	return true;
}

bool CAN_Protocol_DecodeHumanCalibSettings(const CAN_Frame* frame,
		CAN_Protocol_HumanCalibSettingsData* data) {
	if (frame == NULL || data == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_CALIB_SETTINGS);
	if (!frame_matches(frame, def)) {
		return false;
	}

	uint32_t values[CAN_PROTOCOL_MAX_FIELDS];
	decode_fields(def, frame->data, frame->length_bytes, values);
	data->max_road_deci_deg = (uint16_t)values[HUMAN_CALIB_SETTINGS_MAX_ROAD];
	data->step_duration_ms = (uint16_t)values[HUMAN_CALIB_SETTINGS_STEP_DURATION];
	return true;
}

void CAN_Protocol_EncodeHumanSettings(const CAN_Protocol_HumanSettingsData* data, CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_SETTINGS);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[HUMAN_SETTINGS_P] = data->p;
	values[HUMAN_SETTINGS_I] = data->i;
	values[HUMAN_SETTINGS_D] = data->d;
	values[HUMAN_SETTINGS_WINDOW] = data->window;
	values[HUMAN_SETTINGS_CURRENT_LIMIT] = data->current_limit_mA;
	values[HUMAN_SETTINGS_SUPPLY_MIN] = data->supply_min_decivolt;

	frame->id = def->id;
	frame->is_isExtended = false;
	frame->length_bytes = def->length_bytes;
	encode_fields(def, values, frame->data);
}

void CAN_Protocol_EncodeHumanCalibSettings(const CAN_Protocol_HumanCalibSettingsData* data,
		CAN_Frame* frame) {
	if (data == NULL || frame == NULL) {
		Error_Handler();
	}

	const CAN_Protocol_MessageMetadata* def = find_message(CAN_PROTOCOL_ID_HUMAN_CALIB_SETTINGS);
	uint32_t values[CAN_PROTOCOL_MAX_FIELDS] = {0};
	values[HUMAN_CALIB_SETTINGS_MAX_ROAD] = data->max_road_deci_deg;
	values[HUMAN_CALIB_SETTINGS_STEP_DURATION] = data->step_duration_ms;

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
