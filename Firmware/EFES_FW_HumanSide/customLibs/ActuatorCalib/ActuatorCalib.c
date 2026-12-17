#include "ActuatorCalib.h"
#include "CAN_Protocol.h"
#include "main.h"

#include <stddef.h>

_Noreturn void Error_Handler(void);

static bool initialized;
static ActuatorCalib_State state = ACTUATOR_CALIB_IDLE;
static ActuatorCalib_Failure failure = ACTUATOR_CALIB_FAILURE_NONE;
static ActuatorCalib_Calib calib;
static ActuatorCalib_RoadStatus road;
static uint16_t position_adc;
static uint16_t candidate_zero_adc;
static bool step_pending;
static bool sweep_active_seen;
static bool set_calib_sending;
static uint32_t next_set_calib_ms;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static ActuatorCalib_Failure ActuatorCalib_faultCause(void) {
	if (!road.valid) {
		return ACTUATOR_CALIB_FAILURE_NONE;
	}
	if (road.actuator_fault) {
		return ACTUATOR_CALIB_FAILURE_ACTUATOR;
	}
	if (!road.interlock_ok) {
		return ACTUATOR_CALIB_FAILURE_INTERLOCK;
	}
	if (!road.position_valid) {
		return ACTUATOR_CALIB_FAILURE_POSITION;
	}
	return ACTUATOR_CALIB_FAILURE_NONE;
}

static void ActuatorCalib_sendCalibCommand(bool active, bool step_rx, bool step_lx,
		bool zero_confirmed, bool start_sweep) {
	CAN_Protocol_HumanCalibData data;
	data.is_calib_active = active;
	data.request_step_rx = step_rx;
	data.request_step_lx = step_lx;
	data.is_zero_confirmed = zero_confirmed;
	data.start_steer_sweep = start_sweep;

	CAN_Frame frame;
	CAN_Protocol_EncodeHumanCalib(&data, &frame);
	(void)CAN_Send(&frame);
}

static void ActuatorCalib_sendSetCalib(void) {
	CAN_Protocol_HumanSetCalibData data;
	data.zero_adc = calib.zero_adc;

	CAN_Frame frame;
	CAN_Protocol_EncodeHumanSetCalib(&data, &frame);
	(void)CAN_Send(&frame);
}

static bool ActuatorCalib_canStep(void) {
	if (state != ACTUATOR_CALIB_CENTERING) {
		return false;
	}
	if (step_pending) {
		return false;
	}
	if (ActuatorCalib_faultCause() != ACTUATOR_CALIB_FAILURE_NONE) {
		return false;
	}
	return true;
}

static void ActuatorCalib_checkInitialized(void) {
	if (!initialized) {
		Error_Handler();
	}
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void ActuatorCalib_init(void) {
	state = ACTUATOR_CALIB_IDLE;
	failure = ACTUATOR_CALIB_FAILURE_NONE;
	calib.isValid = false;
	calib.zero_adc = 0;
	road = (ActuatorCalib_RoadStatus){0};
	position_adc = 0;
	candidate_zero_adc = 0;
	step_pending = false;
	sweep_active_seen = false;
	set_calib_sending = false;
	next_set_calib_ms = 0;
	initialized = true;
}

void ActuatorCalib_process(void) {
	ActuatorCalib_checkInitialized();

	const uint32_t now = HAL_GetTick();

	CAN_Message message;
	CAN_Protocol_RoadCalibData road_calib;
	bool have_road_calib = false;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_ROAD_CALIB, &message)	&&
			CAN_Protocol_DecodeRoadCalib(&message.frame, &road_calib)) {
		have_road_calib = true;
		position_adc = road_calib.position_adc;
	}

	if (	have_road_calib						&&
			state == ACTUATOR_CALIB_CENTERING	&&
			road_calib.step_confirmed) {
		step_pending = false;
	}
	if (	have_road_calib					&&
			state == ACTUATOR_CALIB_WAIT_CALIB	&&
			road_calib.is_calib) {
		state = ACTUATOR_CALIB_CENTERING;
	}

	const ActuatorCalib_Failure fault = ActuatorCalib_faultCause();
	if (fault != ACTUATOR_CALIB_FAILURE_NONE) {
		if (	state == ACTUATOR_CALIB_WAIT_ZERO	||
				state == ACTUATOR_CALIB_SWEEP) {
			state = ACTUATOR_CALIB_FAILED;
			failure = fault;
		} else if (	state == ACTUATOR_CALIB_WAIT_CALIB	||
					state == ACTUATOR_CALIB_CENTERING) {
			failure = fault;
		}
	} else if (	state == ACTUATOR_CALIB_WAIT_CALIB	||
				state == ACTUATOR_CALIB_CENTERING	||
				state == ACTUATOR_CALIB_WAIT_ZERO	||
				state == ACTUATOR_CALIB_SWEEP) {
		failure = ACTUATOR_CALIB_FAILURE_NONE;
	}

	if (have_road_calib && fault == ACTUATOR_CALIB_FAILURE_NONE) {
		if (	state == ACTUATOR_CALIB_WAIT_ZERO	&&
				road_calib.is_zero_confirmed) {
			ActuatorCalib_sendCalibCommand(true, false, false, false, true);
			state = ACTUATOR_CALIB_SWEEP;
			sweep_active_seen = false;
		} else if (state == ACTUATOR_CALIB_SWEEP) {
			if (road_calib.steer_sweep_active) {
				sweep_active_seen = true;
			} else if (sweep_active_seen) {
				candidate_zero_adc = road_calib.zero_adc;
				state = ACTUATOR_CALIB_READY;
			}
		}
	}

	const bool need_set =	state == ACTUATOR_CALIB_IDLE	&&
							calib.isValid					&&
							road.valid						&&
							road.need_calib;
	if (need_set) {
		if (!set_calib_sending) {
			set_calib_sending = true;
			next_set_calib_ms = now;
		}
		if ((int32_t)(now - next_set_calib_ms) >= 0) {
			ActuatorCalib_sendSetCalib();
			next_set_calib_ms = now + ACTUATOR_CALIB_SET_PERIOD_MS;
		}
	} else {
		set_calib_sending = false;
	}
}

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

void ActuatorCalib_startCalib(void) {
	ActuatorCalib_checkInitialized();
	if (state != ACTUATOR_CALIB_IDLE) {
		Error_Handler();
	}

	calib.isValid = false;
	calib.zero_adc = 0;
	failure = ACTUATOR_CALIB_FAILURE_NONE;
	step_pending = false;
	sweep_active_seen = false;
	candidate_zero_adc = 0;
	set_calib_sending = false;
	state = ACTUATOR_CALIB_WAIT_CALIB;

	ActuatorCalib_sendCalibCommand(true, false, false, false, false);
}

void ActuatorCalib_requestStepRX(void) {
	ActuatorCalib_checkInitialized();
	if (!ActuatorCalib_canStep()) {
		return;
	}

	ActuatorCalib_sendCalibCommand(true, true, false, false, false);
	step_pending = true;
}

void ActuatorCalib_requestStepLX(void) {
	ActuatorCalib_checkInitialized();
	if (!ActuatorCalib_canStep()) {
		return;
	}

	ActuatorCalib_sendCalibCommand(true, false, true, false, false);
	step_pending = true;
}

void ActuatorCalib_confirmZero(void) {
	ActuatorCalib_checkInitialized();
	if (	state != ACTUATOR_CALIB_CENTERING						||	// Only in the manual centering phase
			step_pending											||	// Wait for the last step first
			ActuatorCalib_faultCause() != ACTUATOR_CALIB_FAILURE_NONE) {	// No active fault
		return;
	}

	ActuatorCalib_sendCalibCommand(true, false, false, true, false);
	state = ACTUATOR_CALIB_WAIT_ZERO;
}

void ActuatorCalib_retry(void) {
	ActuatorCalib_checkInitialized();
	if (	state != ACTUATOR_CALIB_READY	&&	// Retry is valid only on a result screen
			state != ACTUATOR_CALIB_FAILED) {
		Error_Handler();
		return;
	}

	failure = ACTUATOR_CALIB_FAILURE_NONE;
	step_pending = false;
	sweep_active_seen = false;
	candidate_zero_adc = 0;
	state = ACTUATOR_CALIB_CENTERING;
}

void ActuatorCalib_exit(void) {
	ActuatorCalib_checkInitialized();
	if (	state != ACTUATOR_CALIB_READY	&&	// Exit is valid only on a result screen
			state != ACTUATOR_CALIB_FAILED) {
		Error_Handler();
		return;
	}

	if (state == ACTUATOR_CALIB_READY) {
		calib.isValid = true;
		calib.zero_adc = candidate_zero_adc;
	} else {
		calib.isValid = false;
		calib.zero_adc = 0;
	}
	failure = ACTUATOR_CALIB_FAILURE_NONE;
	step_pending = false;
	sweep_active_seen = false;
	candidate_zero_adc = 0;
	set_calib_sending = false;
	state = ACTUATOR_CALIB_IDLE;

	ActuatorCalib_sendCalibCommand(false, false, false, false, false);
}

ActuatorCalib_State ActuatorCalib_getState(void) {
	ActuatorCalib_checkInitialized();
	return state;
}

ActuatorCalib_Failure ActuatorCalib_getFailure(void) {
	ActuatorCalib_checkInitialized();
	return failure;
}

uint16_t ActuatorCalib_getPositionAdc(void) {
	ActuatorCalib_checkInitialized();
	return position_adc;
}

// =========================================================================
// --------------------------- CALIBRATION SET -----------------------------
// =========================================================================

void ActuatorCalib_setCalib(const ActuatorCalib_Calib* set) {
	ActuatorCalib_checkInitialized();
	if (	set == NULL							||	// Provide a calibration
			!set->isValid							||	// Store valid calibrations only
			state != ACTUATOR_CALIB_IDLE) {				// Set is allowed outside calibration
		Error_Handler();
		return;
	}

	calib = *set;
	set_calib_sending = false;
}

void ActuatorCalib_getCalib(ActuatorCalib_Calib* set) {
	ActuatorCalib_checkInitialized();
	if (set == NULL || !calib.isValid) {
		Error_Handler();
		return;
	}

	*set = calib;
}

// =========================================================================
// ----------------------------- ROAD STATUS -------------------------------
// =========================================================================

void ActuatorCalib_updateRoadStatus(const ActuatorCalib_RoadStatus* status) {
	ActuatorCalib_checkInitialized();
	if (status == NULL) {
		Error_Handler();
		return;
	}

	road = *status;
}
