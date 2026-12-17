#include "SteeringSensor.h"
#include "SPI-Master.h"
#include "EllipseFit_double.h"
#include "main.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#if !STEERING_SENSOR_DISABLED

#define STEERING_SENSOR_MAX_ATTEMPTS		4	// First attempt plus three retransmissions
#define STEERING_SENSOR_COMMAND_TIMEOUT_MS	100
#define STEERING_SENSOR_ZERO_POLL_MS		5
#define STEERING_SENSOR_STATUS_POLL_MS		5

#define STEERING_SENSOR_REQUEST_MAX_BYTES	61
#define STEERING_SENSOR_RESPONSE_MAX_BYTES	(8 * STEERING_SENSOR_CALIB_SAMPLES + 4)
#define STEERING_SENSOR_CLOCK_CHUNK			32
#define STEERING_SENSOR_FIT_BYTES			25
#define STEERING_SENSOR_SET_BYTES			58
#define STEERING_SENSOR_TAN_30_DEG			0.5773502691896258

#define STEERING_SENSOR_WAIT_BYTE			0x00

#define STEERING_SENSOR_OP_CAPTURE_ZERO				0x01
#define STEERING_SENSOR_OP_START_CALIB				0x02
#define STEERING_SENSOR_OP_STOP_CALIB				0x03
#define STEERING_SENSOR_OP_ABORT_CALIB				0x04
#define STEERING_SENSOR_OP_READ_ZERO_STATUS			0x05
#define STEERING_SENSOR_OP_READ_CALIB				0x06
#define STEERING_SENSOR_OP_UPLOAD_FIT				0x07
#define STEERING_SENSOR_OP_LOAD_CALIB			0x08
#define STEERING_SENSOR_OP_READ_CALIB_STATUS	0x09
#define STEERING_SENSOR_OP_START_READING		0x0A
#define STEERING_SENSOR_OP_READ_SAMPLE			0x0B
#define STEERING_SENSOR_OP_READ_PLAUSIBILITY_LIMIT	0x0C

#define STEERING_SENSOR_RESULT_OK		0x00
#define STEERING_SENSOR_RESULT_BUSY		0x01
#define STEERING_SENSOR_RESULT_KO		0x02
#define STEERING_SENSOR_RESULT_RESEND	0x03

#define STEERING_SENSOR_ANALYSIS_READ		0
#define STEERING_SENSOR_ANALYSIS_UPLOAD		1

#define STEERING_SENSOR_SAMPLE_RESPONSE_BYTES	14
#define STEERING_SENSOR_FLAG_SAMPLE_VALID		0x01
#define STEERING_SENSOR_FLAG_CHANNEL_A_VALID	0x02
#define STEERING_SENSOR_FLAG_CHANNEL_B_VALID	0x04
#define STEERING_SENSOR_FLAG_PLAUSIBILITY_FAULT	0x08
#define STEERING_SENSOR_RAD_TO_DECI_DEG			0.008742642137616321	// (1800 / pi) / 2^16

typedef struct {
	double	center_cos;
	double	center_sin;
	double	m00;
	double	m01;
	double	m10;
	double	m11;
} SteeringSensor_CorrectionDouble;

static SPI_Device* sensor_device;
static bool initialized;
static SteeringSensor_CalibState state = STEERING_SENSOR_IDLE;
static SteeringSensor_Failure failure = STEERING_SENSOR_FAILURE_NONE;
static SteeringSensor_Calib calib;
static SteeringSensor_Calib pending;
static SteeringSensor_Sample sample;
static uint8_t analysis_step;
static uint8_t upload_attempts;
static bool zero_captured;
static bool reading_active;
static bool have_counter;
static uint8_t last_counter;
static uint16_t plausibility_limit_deci_deg;
static uint32_t sweep_started_ms;
static uint32_t poll_started_ms;
static uint32_t next_poll_ms;
static uint32_t next_sample_ms;
static int32_t fit_cos[STEERING_SENSOR_CALIB_SAMPLES];
static int32_t fit_sin[STEERING_SENSOR_CALIB_SAMPLES];
static uint8_t response_bytes[STEERING_SENSOR_RESPONSE_MAX_BYTES];
static const uint8_t zero_clock[STEERING_SENSOR_CLOCK_CHUNK] = {0};

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static uint16_t SteeringSensor_crc16(const uint8_t* data, size_t length) {
	uint16_t crc = 0xFFFF;

	for (size_t i = 0; i < length; i++) {
		crc ^= (uint16_t)data[i] << 8;
		for (uint8_t bit = 0; bit < 8; bit++) {
			if ((crc & 0x8000) != 0) {
				crc = (uint16_t)((crc << 1) ^ 0x1021);
			} else {
				crc <<= 1;
			}
		}
	}

	return crc;
}

static void SteeringSensor_putU16(uint8_t* out, uint16_t value) {
	out[0] = (uint8_t)value;
	out[1] = (uint8_t)(value >> 8);
}

static uint16_t SteeringSensor_getU16(const uint8_t* in) {
	return (uint16_t)in[0] | ((uint16_t)in[1] << 8);
}

static void SteeringSensor_putI32(uint8_t* out, int32_t value) {
	uint32_t raw = (uint32_t)value;
	out[0] = (uint8_t)raw;
	out[1] = (uint8_t)(raw >> 8);
	out[2] = (uint8_t)(raw >> 16);
	out[3] = (uint8_t)(raw >> 24);
}

static int32_t SteeringSensor_getI32(const uint8_t* in) {
	uint32_t raw = (uint32_t)in[0] |
			((uint32_t)in[1] << 8) |
			((uint32_t)in[2] << 16) |
			((uint32_t)in[3] << 24);
	return (int32_t)raw;
}

static size_t SteeringSensor_buildRequest(uint8_t* frame, uint8_t opcode,
		const uint8_t* payload, size_t payload_length) {
	frame[0] = opcode;
	if (payload_length > 0) {
		memcpy(&frame[1], payload, payload_length);
	}
	const uint16_t crc = SteeringSensor_crc16(frame, 1 + payload_length);
	SteeringSensor_putU16(&frame[1 + payload_length], crc);
	return 1 + payload_length + 2;
}

static void SteeringSensor_select(void) {
	if (sensor_device == NULL || !SPI_select(sensor_device)) {
		Error_Handler();
	}
}

static void SteeringSensor_deselect(void) {
	SPI_deselect(sensor_device);
}

static void SteeringSensor_sendCommand(uint8_t opcode, const uint8_t* payload, size_t payload_length) {
	uint8_t frame[STEERING_SENSOR_REQUEST_MAX_BYTES];
	const size_t length = SteeringSensor_buildRequest(frame, opcode, payload, payload_length);
	if (!SPI_send_auto(sensor_device, frame, length)) {
		Error_Handler();
	}
}

static void SteeringSensor_sendRequestWithWait(uint8_t opcode, const uint8_t* payload,
		size_t payload_length) {
	uint8_t frame[STEERING_SENSOR_REQUEST_MAX_BYTES + 1];
	const size_t length = SteeringSensor_buildRequest(frame, opcode, payload, payload_length);
	frame[length] = STEERING_SENSOR_WAIT_BYTE;
	SPI_transfer(sensor_device, frame, NULL, length + 1);
}

static void SteeringSensor_clockResponse(uint8_t* rx, size_t length) {
	size_t offset = 0;
	while (offset < length) {
		size_t chunk = length - offset;
		if (chunk > STEERING_SENSOR_CLOCK_CHUNK) {
			chunk = STEERING_SENSOR_CLOCK_CHUNK;
		}
		SPI_transfer(sensor_device, zero_clock, &rx[offset], chunk);
		offset += chunk;
	}
}

static void SteeringSensor_fail(SteeringSensor_Failure reason) {
	failure = reason;
	state = STEERING_SENSOR_CALIB_FAILED;
}

static bool SteeringSensor_exchangeFixed(uint8_t opcode, const uint8_t* payload,
		size_t payload_length, uint8_t* response, size_t response_length) {
	for (uint8_t attempt = 0; attempt < STEERING_SENSOR_MAX_ATTEMPTS; attempt++) {
		SteeringSensor_select();
		SteeringSensor_sendRequestWithWait(opcode, payload, payload_length);
		SteeringSensor_clockResponse(response, response_length);
		SteeringSensor_deselect();

		const uint16_t received_crc = SteeringSensor_getU16(&response[response_length - 2]);
		const uint16_t expected_crc = SteeringSensor_crc16(response, response_length - 2);
		if (	response[0] != opcode			||	// The response must answer the request
				received_crc != expected_crc	||	// The response CRC must match
				response[1] == STEERING_SENSOR_RESULT_RESEND) {	// The FPGA asks to send the request again
			continue;
		}

		return true;
	}

	Error_Handler();
	return false;
}

static bool SteeringSensor_readCalibBlock(uint16_t count) {
	const size_t sample_bytes = (size_t)count * 8;
	const size_t ok_length = 2 + sample_bytes + 2;

	for (uint8_t attempt = 0; attempt < STEERING_SENSOR_MAX_ATTEMPTS; attempt++) {
		SteeringSensor_select();
		SteeringSensor_sendRequestWithWait(STEERING_SENSOR_OP_READ_CALIB, NULL, 0);
		SteeringSensor_clockResponse(response_bytes, 2);

		const uint8_t header_opcode = response_bytes[0];
		const uint8_t header_result = response_bytes[1];
		if (	header_opcode == STEERING_SENSOR_OP_READ_CALIB	&&
				header_result == STEERING_SENSOR_RESULT_OK) {
			SteeringSensor_clockResponse(&response_bytes[2], sample_bytes + 2);
			SteeringSensor_deselect();

			const uint16_t received_crc = SteeringSensor_getU16(&response_bytes[ok_length - 2]);
			const uint16_t expected_crc = SteeringSensor_crc16(response_bytes, ok_length - 2);
			if (received_crc != expected_crc) {
				continue;
			}

			return true;
		}

		SteeringSensor_clockResponse(&response_bytes[2], 2);
		SteeringSensor_deselect();

		const uint16_t received_crc = SteeringSensor_getU16(&response_bytes[2]);
		const uint16_t expected_crc = SteeringSensor_crc16(response_bytes, 2);
		if (received_crc != expected_crc) {
			continue;
		}
		if (	header_opcode == STEERING_SENSOR_OP_READ_CALIB	&&
				header_result == STEERING_SENSOR_RESULT_KO) {
			Error_Handler();
			return false;
		}
	}

	Error_Handler();
	return false;
}

static bool SteeringSensor_toFixed(double value, double scale, int32_t* out) {
	const double scaled = round(value * scale);
	if (	!isfinite(scaled)					||
			scaled < (double)INT32_MIN		||
			scaled > (double)INT32_MAX) {
		return false;
	}
	*out = (int32_t)scaled;
	return true;
}

static void SteeringSensor_encodeFitBytes(const SteeringSensor_DieFit* fit, uint8_t* out) {
	SteeringSensor_putI32(&out[0], fit->center_cos);
	SteeringSensor_putI32(&out[4], fit->center_sin);
	SteeringSensor_putI32(&out[8], fit->m00);
	SteeringSensor_putI32(&out[12], fit->m01);
	SteeringSensor_putI32(&out[16], fit->m10);
	SteeringSensor_putI32(&out[20], fit->m11);
	out[24] = (uint8_t)fit->direction;
}

static void SteeringSensor_encodeSet(const SteeringSensor_Calib* set, uint8_t* out) {
	SteeringSensor_encodeFitBytes(&set->fit[0], &out[0]);
	SteeringSensor_encodeFitBytes(&set->fit[1], &out[STEERING_SENSOR_FIT_BYTES]);
	SteeringSensor_putI32(&out[2 * STEERING_SENSOR_FIT_BYTES], set->zero[0]);
	SteeringSensor_putI32(&out[2 * STEERING_SENSOR_FIT_BYTES + 4], set->zero[1]);
}

static bool SteeringSensor_fitDie(uint16_t count,
		SteeringSensor_CorrectionDouble* correction, int8_t* direction) {
	int64_t area = 0;
	uint16_t previous = count - 1;
	for (uint16_t i = 0; i < count; i++) {
		area += (int64_t)fit_cos[previous] * fit_sin[i] -
				(int64_t)fit_sin[previous] * fit_cos[i];
		previous = i;
	}
	if (area == 0) {
		return false;
	}

	const EllipseDouble fit = FitEllipse_double(fit_cos, fit_sin, (int16_t)count);
	if (	!fit.isValid				||	// The solver must return an ellipse
			!isfinite(fit.centerX)		||	// The cosine offset must be finite
			!isfinite(fit.centerY)		||	// The sine offset must be finite
			!isfinite(fit.rotationAngle)	||	// The ellipse orientation must be finite
			!isfinite(fit.xAxis)		||	// The first semi-axis must be finite
			!isfinite(fit.yAxis)		||	// The second semi-axis must be finite
			fit.xAxis <= 0.0			||	// The first semi-axis must be positive
			fit.yAxis <= 0.0) {			// The second semi-axis must be positive
		return false;
	}

	const double rotation_cos = cos(fit.rotationAngle);
	const double rotation_sin = sin(fit.rotationAngle);
	correction->center_cos = fit.centerX;
	correction->center_sin = fit.centerY;
	correction->m00 = rotation_cos / fit.xAxis;
	correction->m01 = rotation_sin / fit.xAxis;
	correction->m10 = -rotation_sin / fit.yAxis;
	correction->m11 = rotation_cos / fit.yAxis;

	if (area > 0) {
		*direction = 1;
	} else {
		*direction = -1;
	}
	return true;
}

static bool SteeringSensor_encodeDieFit(const SteeringSensor_CorrectionDouble* correction,
		int8_t direction, SteeringSensor_DieFit* fit) {
	if (	!SteeringSensor_toFixed(correction->center_cos, 65536.0, &fit->center_cos)		||
			!SteeringSensor_toFixed(correction->center_sin, 65536.0, &fit->center_sin)		||
			!SteeringSensor_toFixed(correction->m00, 16777216.0, &fit->m00)					||
			!SteeringSensor_toFixed(correction->m01, 16777216.0, &fit->m01)					||
			!SteeringSensor_toFixed(correction->m10, 16777216.0, &fit->m10)					||
			!SteeringSensor_toFixed(correction->m11, 16777216.0, &fit->m11)) {
		return false;
	}
	fit->direction = direction;
	return true;
}

static bool SteeringSensor_checkJumps(const SteeringSensor_CorrectionDouble* correction,
		uint16_t count) {
	for (uint16_t i = 0; i + 1 < count; i++) {
		const double dc1 = (double)fit_cos[i] - correction->center_cos;
		const double ds1 = (double)fit_sin[i] - correction->center_sin;
		const double x1 = correction->m00 * dc1 + correction->m01 * ds1;
		const double y1 = correction->m10 * dc1 + correction->m11 * ds1;
		const double dc2 = (double)fit_cos[i + 1] - correction->center_cos;
		const double ds2 = (double)fit_sin[i + 1] - correction->center_sin;
		const double x2 = correction->m00 * dc2 + correction->m01 * ds2;
		const double y2 = correction->m10 * dc2 + correction->m11 * ds2;

		const double dot = x1 * x2 + y1 * y2;
		double cross = x1 * y2 - y1 * x2;
		if (cross < 0.0) {
			cross = -cross;
		}
		if (	dot <= 0.0								||
				cross > dot * STEERING_SENSOR_TAN_30_DEG) {
			return false;
		}
	}

	return true;
}

static void SteeringSensor_sendFitUpload(void) {
	uint8_t payload[2 * STEERING_SENSOR_FIT_BYTES];
	SteeringSensor_encodeFitBytes(&pending.fit[0], &payload[0]);
	SteeringSensor_encodeFitBytes(&pending.fit[1], &payload[STEERING_SENSOR_FIT_BYTES]);
	SteeringSensor_sendCommand(STEERING_SENSOR_OP_UPLOAD_FIT, payload, sizeof(payload));
}

static void SteeringSensor_runReadAndFit(void) {
	uint8_t stop_response[6];
	if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_STOP_CALIB, NULL, 0, stop_response,
			sizeof(stop_response))) {
		return;
	}
	if (stop_response[1] != STEERING_SENSOR_RESULT_OK) {
		Error_Handler();
		return;
	}

	const uint16_t count = SteeringSensor_getU16(&stop_response[2]);
	if (count > STEERING_SENSOR_CALIB_SAMPLES) {
		Error_Handler();
		return;
	}
	if (count < STEERING_SENSOR_MIN_SAMPLES) {
		SteeringSensor_fail(STEERING_SENSOR_FAILURE_TOO_FEW_SAMPLES);
		return;
	}

	if (!SteeringSensor_readCalibBlock(count)) {
		return;
	}

	pending = (SteeringSensor_Calib){0};
	for (uint8_t die = 0; die < STEERING_SENSOR_DIE_COUNT; die++) {
		for (uint16_t i = 0; i < count; i++) {
			const uint8_t* sample = &response_bytes[2 + (size_t)i * 8 + (size_t)die * 4];
			fit_cos[i] = SteeringSensor_getU16(&sample[0]);
			fit_sin[i] = SteeringSensor_getU16(&sample[2]);
		}

		SteeringSensor_CorrectionDouble correction;
		int8_t direction;
		if (!SteeringSensor_fitDie(count, &correction, &direction)) {
			SteeringSensor_fail(STEERING_SENSOR_FAILURE_FIT_INVALID);
			return;
		}
		if (!SteeringSensor_encodeDieFit(&correction, direction, &pending.fit[die])) {
			SteeringSensor_fail(STEERING_SENSOR_FAILURE_FIT_INVALID);
			return;
		}
		if (!SteeringSensor_checkJumps(&correction, count)) {
			SteeringSensor_fail(STEERING_SENSOR_FAILURE_JUMP_TOO_LARGE);
			return;
		}
	}

	SteeringSensor_sendFitUpload();
	upload_attempts = 1;
	poll_started_ms = HAL_GetTick();
	next_poll_ms = poll_started_ms;
	analysis_step = STEERING_SENSOR_ANALYSIS_UPLOAD;
}

static void SteeringSensor_pollZero(uint32_t now) {
	if (now < next_poll_ms) {
		return;
	}

	uint8_t response[4];
	if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_READ_ZERO_STATUS, NULL, 0, response,
			sizeof(response))) {
		return;
	}

	if (response[1] == STEERING_SENSOR_RESULT_OK) {
		zero_captured = true;
		state = STEERING_SENSOR_WAIT_LEFT_STOP;
		return;
	}
	if (response[1] == STEERING_SENSOR_RESULT_BUSY) {
		if (now - poll_started_ms >= STEERING_SENSOR_COMMAND_TIMEOUT_MS) {
			Error_Handler();
			return;
		}
		next_poll_ms = now + STEERING_SENSOR_ZERO_POLL_MS;
		return;
	}

	Error_Handler();
}

static void SteeringSensor_pollUploadStatus(uint32_t now) {
	if (now < next_poll_ms) {
		return;
	}

	uint8_t response[14];
	if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_READ_CALIB_STATUS, NULL, 0, response,
			sizeof(response))) {
		return;
	}

	const uint8_t status = response[1];
	if (status == STEERING_SENSOR_RESULT_BUSY) {
		if (now - poll_started_ms >= STEERING_SENSOR_COMMAND_TIMEOUT_MS) {
			Error_Handler();
			return;
		}
		next_poll_ms = now + STEERING_SENSOR_STATUS_POLL_MS;
		return;
	}
	if (status != STEERING_SENSOR_RESULT_OK) {
		Error_Handler();
		return;
	}

	pending.zero[0] = SteeringSensor_getI32(&response[4]);
	pending.zero[1] = SteeringSensor_getI32(&response[8]);
	uint8_t set_bytes[STEERING_SENSOR_SET_BYTES];
	SteeringSensor_encodeSet(&pending, set_bytes);
	const uint16_t expected_crc = SteeringSensor_crc16(set_bytes, sizeof(set_bytes));
	if (SteeringSensor_getU16(&response[2]) == expected_crc) {
		pending.isValid = true;
		calib = pending;
		state = STEERING_SENSOR_CALIB_READY;
		failure = STEERING_SENSOR_FAILURE_NONE;
		return;
	}

	if (upload_attempts >= STEERING_SENSOR_MAX_ATTEMPTS) {
		Error_Handler();
		return;
	}
	SteeringSensor_sendFitUpload();
	upload_attempts++;
	poll_started_ms = now;
	next_poll_ms = now;
}

static void SteeringSensor_loadCalib(const SteeringSensor_Calib* set) {
	uint8_t set_bytes[STEERING_SENSOR_SET_BYTES];
	SteeringSensor_encodeSet(set, set_bytes);
	const uint16_t expected_crc = SteeringSensor_crc16(set_bytes, sizeof(set_bytes));

	for (uint8_t attempt = 0; attempt < STEERING_SENSOR_MAX_ATTEMPTS; attempt++) {
		SteeringSensor_sendCommand(STEERING_SENSOR_OP_LOAD_CALIB, set_bytes,
				sizeof(set_bytes));
		const uint32_t started_ms = HAL_GetTick();
		uint32_t next_ms = started_ms;
		bool retry = false;

		while (!retry) {
			const uint32_t now = HAL_GetTick();
			if (now < next_ms) {
				continue;
			}

			uint8_t response[14];
			if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_READ_CALIB_STATUS, NULL, 0,
					response, sizeof(response))) {
				return;
			}
			const uint8_t status = response[1];
			if (status == STEERING_SENSOR_RESULT_BUSY) {
				if (now - started_ms >= STEERING_SENSOR_COMMAND_TIMEOUT_MS) {
					Error_Handler();
					return;
				}
				next_ms = now + STEERING_SENSOR_STATUS_POLL_MS;
			} else if (status == STEERING_SENSOR_RESULT_OK) {
				if (SteeringSensor_getU16(&response[2]) == expected_crc) {
					return;
				}
				retry = true;
			} else {
				Error_Handler();
				return;
			}
		}
	}

	Error_Handler();
}

static int16_t SteeringSensor_radToDeciDeg(int32_t rad_fixed) {
	const double deci_deg = (double)rad_fixed * STEERING_SENSOR_RAD_TO_DECI_DEG;
	return (int16_t)lround(deci_deg);
}

static SteeringSensor_SampleState SteeringSensor_sampleState(bool channel_a_valid,
		bool channel_b_valid, bool plausibility_fault) {
	if (!channel_a_valid && !channel_b_valid) {
		return STEERING_SENSOR_SAMPLE_BOTH_CHANNELS_INVALID;
	}
	if (!channel_a_valid) {
		return STEERING_SENSOR_SAMPLE_CHANNEL_A_INVALID;
	}
	if (!channel_b_valid) {
		return STEERING_SENSOR_SAMPLE_CHANNEL_B_INVALID;
	}
	if (plausibility_fault) {
		return STEERING_SENSOR_SAMPLE_PLAUSIBILITY_FAULT;
	}
	return STEERING_SENSOR_SAMPLE_OK;
}

static void SteeringSensor_readPlausibilityLimit(void) {
	uint8_t response[6];
	if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_READ_PLAUSIBILITY_LIMIT, NULL, 0,
			response, sizeof(response))) {
		return;
	}
	if (response[1] != STEERING_SENSOR_RESULT_OK) {
		Error_Handler();
		return;
	}

	plausibility_limit_deci_deg = SteeringSensor_getU16(&response[2]);
	if (plausibility_limit_deci_deg == 0) {
		Error_Handler();
		return;
	}
	sample.deviation_limit_deci_deg = plausibility_limit_deci_deg;
}

static void SteeringSensor_readSample(uint32_t now) {
	uint8_t response[STEERING_SENSOR_SAMPLE_RESPONSE_BYTES];
	if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_READ_SAMPLE, NULL, 0, response,
			sizeof(response))) {
		return;
	}
	if (response[1] != STEERING_SENSOR_RESULT_OK) {
		Error_Handler();
		return;
	}

	const uint8_t flags = response[10];
	sample.channel_a_angle_deci_deg = SteeringSensor_radToDeciDeg(SteeringSensor_getI32(&response[2]));
	sample.channel_b_angle_deci_deg = SteeringSensor_radToDeciDeg(SteeringSensor_getI32(&response[6]));
	sample.channel_a_valid = (flags & STEERING_SENSOR_FLAG_CHANNEL_A_VALID) != 0;
	sample.channel_b_valid = (flags & STEERING_SENSOR_FLAG_CHANNEL_B_VALID) != 0;
	sample.plausibility_fault = (flags & STEERING_SENSOR_FLAG_PLAUSIBILITY_FAULT) != 0;
	sample.counter = response[11];
	sample.valid = (flags & STEERING_SENSOR_FLAG_SAMPLE_VALID) != 0;
	sample.deviation_limit_deci_deg = plausibility_limit_deci_deg;
	if (sample.valid) {
		sample.state = SteeringSensor_sampleState(sample.channel_a_valid,
				sample.channel_b_valid, sample.plausibility_fault);
		if (!have_counter || sample.counter != last_counter) {
			have_counter = true;
			last_counter = sample.counter;
			sample.received_at_ms = now;
		}
	} else {
		sample.state = STEERING_SENSOR_SAMPLE_OK;
	}
}

// =========================================================================
// ------------------------------- LIFECYCLE -------------------------------
// =========================================================================

void SteeringSensor_init(void) {
	if (initialized) {
		return;
	}

	SPI_init(SPI3, false, false, false);
	HAL_GPIO_WritePin(SENSOR_SPI_nCS_GPIO_Port, SENSOR_SPI_nCS_Pin, GPIO_PIN_SET);
	sensor_device = SPI_device_create(SPI3, SENSOR_SPI_nCS_GPIO_Port, SENSOR_SPI_nCS_Pin,
			STEERING_SENSOR_SPI_MAX_KHZ);
	initialized = true;
	state = STEERING_SENSOR_IDLE;
	failure = STEERING_SENSOR_FAILURE_NONE;
	zero_captured = false;
	reading_active = false;
	have_counter = false;
	sample = (SteeringSensor_Sample){0};
	analysis_step = STEERING_SENSOR_ANALYSIS_READ;
	SteeringSensor_readPlausibilityLimit();
}

void SteeringSensor_process(void) {
	if (!initialized) {
		return;
	}

	const uint32_t now = HAL_GetTick();
	switch (state) {
		case STEERING_SENSOR_CAPTURE_ZERO:
			SteeringSensor_pollZero(now);
			break;
		case STEERING_SENSOR_WAIT_SWEEP_START:
			if (now - sweep_started_ms >= STEERING_SENSOR_CALIB_START_DELAY_MS) {
				state = STEERING_SENSOR_SWEEP;
			}
			break;
		case STEERING_SENSOR_SWEEP:
			if (now - sweep_started_ms >= STEERING_SENSOR_MAX_SWEEP_MS) {
				SteeringSensor_sendCommand(STEERING_SENSOR_OP_ABORT_CALIB, NULL, 0);
				SteeringSensor_fail(STEERING_SENSOR_FAILURE_SWEEP_TIMEOUT);
			}
			break;
		case STEERING_SENSOR_ANALYSING:
			if (analysis_step == STEERING_SENSOR_ANALYSIS_READ) {
				SteeringSensor_runReadAndFit();
			} else {
				SteeringSensor_pollUploadStatus(now);
			}
			break;
		default:
			break;
	}

	if (reading_active && now >= next_sample_ms) {
		SteeringSensor_readSample(now);
		next_sample_ms = now + STEERING_SENSOR_SAMPLE_PERIOD_MS;
	}
}

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

void SteeringSensor_startCalib(void) {
	if (	!initialized								||
			(state != STEERING_SENSOR_IDLE			&&
			 state != STEERING_SENSOR_CALIB_FAILED)) {
		Error_Handler();
		return;
	}

	reading_active = false;
	have_counter = false;
	sample.valid = false;
	sample.received_at_ms = 0;
	failure = STEERING_SENSOR_FAILURE_NONE;
	if (zero_captured) {
		state = STEERING_SENSOR_WAIT_LEFT_STOP;
	} else {
		state = STEERING_SENSOR_WAIT_ZERO;
	}
}

void SteeringSensor_confirmStep(void) {
	if (!initialized) {
		Error_Handler();
		return;
	}

	const uint32_t now = HAL_GetTick();
	switch (state) {
		case STEERING_SENSOR_WAIT_ZERO:
			SteeringSensor_sendCommand(STEERING_SENSOR_OP_CAPTURE_ZERO, NULL, 0);
			poll_started_ms = now;
			next_poll_ms = now;
			state = STEERING_SENSOR_CAPTURE_ZERO;
			break;
		case STEERING_SENSOR_WAIT_LEFT_STOP:
			SteeringSensor_sendCommand(STEERING_SENSOR_OP_START_CALIB, NULL, 0);
			sweep_started_ms = now;
			state = STEERING_SENSOR_WAIT_SWEEP_START;
			break;
		case STEERING_SENSOR_SWEEP:
			analysis_step = STEERING_SENSOR_ANALYSIS_READ;
			state = STEERING_SENSOR_ANALYSING;
			break;
		default:
			Error_Handler();
			break;
	}
}

void SteeringSensor_leaveResult(void) {
	if (	!initialized											||
			(state != STEERING_SENSOR_CALIB_READY			&&
			 state != STEERING_SENSOR_CALIB_FAILED)) {
		Error_Handler();
		return;
	}

	failure = STEERING_SENSOR_FAILURE_NONE;
	zero_captured = false;
	state = STEERING_SENSOR_IDLE;
}

// =========================================================================
// ------------------------- STATUS AND CALIBRATION ------------------------
// =========================================================================

SteeringSensor_CalibState SteeringSensor_getCalibState(void) {
	if (!initialized) {
		Error_Handler();
		return STEERING_SENSOR_IDLE;
	}
	return state;
}

SteeringSensor_Failure SteeringSensor_getFailure(void) {
	if (!initialized) {
		Error_Handler();
		return STEERING_SENSOR_FAILURE_NONE;
	}
	return failure;
}

void SteeringSensor_setCalib(const SteeringSensor_Calib* set) {
	if (	!initialized				||
			set == NULL					||
			!set->isValid				||
			state != STEERING_SENSOR_IDLE	||
			reading_active) {
		Error_Handler();
		return;
	}

	calib = *set;
	SteeringSensor_loadCalib(&calib);
	sample.valid = false;
	sample.received_at_ms = 0;
	have_counter = false;
}

void SteeringSensor_getCalib(SteeringSensor_Calib* set) {
	if (!initialized || set == NULL || !calib.isValid) {
		Error_Handler();
		return;
	}

	*set = calib;
}

// =========================================================================
// ----------------------------- NORMAL USE --------------------------------
// =========================================================================

void SteeringSensor_startReading(void) {
	if (	!initialized			||
			!calib.isValid			||
			reading_active			||
			(state != STEERING_SENSOR_IDLE		&&
			 state != STEERING_SENSOR_CALIB_READY	&&
			 state != STEERING_SENSOR_CALIB_FAILED)) {
		Error_Handler();
		return;
	}

	uint8_t response[4];
	if (!SteeringSensor_exchangeFixed(STEERING_SENSOR_OP_START_READING, NULL, 0, response,
			sizeof(response))) {
		return;
	}
	if (response[1] != STEERING_SENSOR_RESULT_OK) {
		Error_Handler();
		return;
	}

	reading_active = true;
	have_counter = false;
	sample.valid = false;
	sample.received_at_ms = 0;
	next_sample_ms = HAL_GetTick();
}

const SteeringSensor_Sample* SteeringSensor_getSample(void) {
	if (!initialized) {
		Error_Handler();
		return NULL;
	}
	return &sample;
}

#else

static SteeringSensor_Sample disabled_sample;
static SteeringSensor_CalibState disabled_state = STEERING_SENSOR_IDLE;
static SteeringSensor_Failure disabled_failure = STEERING_SENSOR_FAILURE_NONE;

void SteeringSensor_init(void) {
	disabled_sample = (SteeringSensor_Sample){0};
	disabled_state = STEERING_SENSOR_IDLE;
	disabled_failure = STEERING_SENSOR_FAILURE_NONE;
}

void SteeringSensor_process(void) {
}

void SteeringSensor_startCalib(void) {
	disabled_state = STEERING_SENSOR_CALIB_FAILED;
	disabled_failure = STEERING_SENSOR_FAILURE_NONE;
}

void SteeringSensor_confirmStep(void) {
}

void SteeringSensor_leaveResult(void) {
	disabled_state = STEERING_SENSOR_IDLE;
	disabled_failure = STEERING_SENSOR_FAILURE_NONE;
}

SteeringSensor_CalibState SteeringSensor_getCalibState(void) {
	return disabled_state;
}

SteeringSensor_Failure SteeringSensor_getFailure(void) {
	return disabled_failure;
}

void SteeringSensor_setCalib(const SteeringSensor_Calib* calib) {
	(void)calib;
}

void SteeringSensor_getCalib(SteeringSensor_Calib* calib) {
	(void)calib;
}

void SteeringSensor_startReading(void) {
}

const SteeringSensor_Sample* SteeringSensor_getSample(void) {
	return &disabled_sample;
}

#endif
