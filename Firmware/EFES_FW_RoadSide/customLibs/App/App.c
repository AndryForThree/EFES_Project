#include "App.h"

#include "main.h"
#include "adc.h"
#include "EFES_ADC.h"
#include "CAN.h"
#include "CAN_Protocol.h"
#include "DRV8874.h"
#include "MotorControl.h"
#include "Kinematics.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>

// =========================================================================
// ------------------------------ CONFIGURATION ----------------------------
// =========================================================================

#define APP_ADC_MAX_RAW						4095
#define APP_CONTROL_PERIOD_MS				1		// TIM2 and ADC1 run at 1 kHz
#define APP_FEEDBACK_PERIOD_MS				10		// Road Feedback at 100 Hz
#define APP_REQUEST_TIMEOUT_MS				25		// 2.5 Steering Request periods
#define APP_LED_BLINK_HALF_PERIOD_MS		500		// Alive LED period is 1 s

#define APP_MOTOR_CURRENT_LIMIT_DEFAULT_MA	3000
#define APP_MOTOR_CURRENT_LIMIT_MAX_MA		3000
#define APP_MAX_ROAD_DEFAULT_DECI_DEG		250
#define APP_MAX_ROAD_MIN_DECI_DEG			50
#define APP_MAX_ROAD_MAX_DECI_DEG			450
#define APP_STEP_DURATION_DEFAULT_MS		1
#define APP_MOTOR_SUPPLY_MIN_DEFAULT_DV		90
#define APP_MOTOR_SUPPLY_MIN_DV_MIN			50
#define APP_MOTOR_SUPPLY_MIN_DV_MAX			150

#define APP_TARGET_MAX_WHEEL_MDEG			45000	// 45.000 deg, same as Human Side limit
#define APP_SWEEP_TOTAL_MS					5000	// Center, right, left, center
#define APP_SWEEP_HOLD_MS					200		// Hold at center before sweep end

// Position potentiometer circuit: pot from 3V3 to R_G, wiper through R_F, pull-down R_PD
#define POSITION_POT_R_OHM			10000
#define POSITION_POT_R_G_OHM		1000
#define POSITION_POT_R_F_OHM		3300
#define POSITION_POT_R_PD_OHM		100000
#define POSITION_POT_TRAVEL_DEG		300		// Electrical travel from the datasheet, verify on bench
#define POSITION_ADC_MIN_VALID_MV	150		// Below this the wiper is open-circuit
// Worst-case minimum valid voltage:
// V_SUPPLY,min * R_G,min / (R_POT,max + R_G,min) * R_PD,min / (R_PD,min + R_F,max + (R_POT,max || R_G,min))
// = 3.135 * 9.5 / (12 + 9.5) * 95 / (95 + 3.465 + 0.880) = 0.220 V
// with R_POT +-20%, R_G/R_F/R_PD +-5% and 3V3 +-5%

// Speed potentiometer circuit: same topology with its own component values
#define SPEED_POT_R_OHM				100000
#define SPEED_POT_R_G_OHM			10000
#define SPEED_POT_R_F_OHM			1000
#define SPEED_POT_R_PD_OHM			100000
#define SPEED_ADC_MIN_VALID_MV		150		// Below this the wiper is open-circuit
// Worst-case minimum valid voltage:
// V_SUPPLY,min * R_G,min / (R_POT,max + R_G,min) * R_PD,min / (R_PD,min + R_F,max + (R_POT,max || R_G,min))
// = 3.135 * 9.5 / (120 + 9.5) * 95 / (95 + 1.05 + 8.803) = 0.208 V
// with R_POT +-20%, R_G/R_F/R_PD +-5% and 3V3 +-5%

#define SPEED_MAPPING_MARGIN_PERCENT	5		// Margin inside the real range, both ends
#define SPEED_MAX_KMH					180		// Same as Human Side full scale
#define SENSOR_SUPPLY_MV				3300	// 3V3 rail, pots and ADC reference

// Verify on bench: +1 when increasing pot angle means turning right
#define POSITION_SIGN					1
// Verify on bench: +1 when positive duty turns the shaft toward increasing angle
#define MOTOR_SIGN						1

// =========================================================================
// --------------------------------- TYPES ---------------------------------
// =========================================================================

typedef enum {
	CALIB_IDLE,
	CALIB_CENTERING,
	CALIB_STEP,
	CALIB_SWEEP
} App_CalibState;

// =========================================================================
// -------------------------------- STATE ----------------------------------
// =========================================================================

static DRV8874_Object driver;
static ADC_Signal position_signal = { &hadc1, ADC_RANK_1, ADC_CHANNEL_5 };
static ADC_Signal speed_signal = { &hadc1, ADC_RANK_2, ADC_CHANNEL_11 };
static ADC_Signal motor_supply_signal = { &hadc2, ADC_RANK_2, ADC_CHANNEL_1 };

static bool controlUpdateNeeded;

// Position sensor
static uint16_t position_raw;
static bool position_valid;
static int32_t position_abs_mdeg;

// Speed sensor
static bool speed_valid;
static uint16_t speed_kmh;
static float speed_threshold_low_mV;
static float speed_threshold_high_mV;

// Motor supply monitor
static uint32_t motor_supply_voltage_mV;
static bool motor_supply_valid;
static uint16_t motor_supply_decivolt;
static bool motor_supply_low_latched;
static uint8_t supply_min_decivolt;

// Interlock and fault
static bool interlock_ok;
static volatile bool actuator_fault_latched;

// Steering Request
static int16_t request_target_deci_deg;
static bool request_valid;
static uint32_t request_time_ms;
static bool request_timed_out;

// Settings
static bool control_settings_received;
static bool calib_settings_received;
static bool need_settings;
static uint16_t max_road_deci_deg;
static uint16_t step_duration_ms;

// Calibration
static bool need_calib;
static int32_t zero_mdeg;
static bool calib_active;
static App_CalibState calib_state;
static bool candidate_zero_valid;
static uint16_t candidate_zero_raw;
static int32_t candidate_zero_mdeg;
static bool sweep_success;
static int8_t step_direction;
static uint32_t step_remaining_ticks;
static uint32_t sweep_elapsed_ticks;

static bool motor_control_active;
static uint32_t next_feedback_ms;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

// Exact fraction of the position pot from the wiper voltage ratio (quadratic inversion)
static float App_positionFraction(uint32_t raw, bool* in_range) {
	const float y = (float)raw / (float)APP_ADC_MAX_RAW;
	const float r = (float)POSITION_POT_R_OHM;
	const float g = (float)POSITION_POT_R_G_OHM;
	const float f = (float)POSITION_POT_R_F_OHM;
	const float p = (float)POSITION_POT_R_PD_OHM;

	const float a = -y * r * r;
	const float b = y * r * (r - g) - p * r;
	const float c = y * ((p + f) * (r + g) + r * g) - p * g;

	float fraction = 0.0f;
	bool valid = false;
	if (a != 0.0f) {
		const float discriminant = b * b - 4.0f * a * c;
		if (discriminant >= 0.0f) {
			fraction = (-b - sqrtf(discriminant)) / (2.0f * a);
			valid = fraction >= 0.0f && fraction <= 1.0f;
		}
	}
	if (in_range != NULL) {
		*in_range = valid;
	}
	if (fraction < 0.0f) {
		fraction = 0.0f;
	}
	if (fraction > 1.0f) {
		fraction = 1.0f;
	}
	return fraction;
}

static int32_t App_positionFromFraction(float fraction) {
	const int32_t mdeg = (int32_t)(fraction * (float)(POSITION_POT_TRAVEL_DEG * 1000) + 0.5f);
	return POSITION_SIGN * mdeg;
}

static void App_speedThresholdsInit(void) {
	const float r = (float)SPEED_POT_R_OHM;
	const float g = (float)SPEED_POT_R_G_OHM;
	const float f = (float)SPEED_POT_R_F_OHM;
	const float p = (float)SPEED_POT_R_PD_OHM;
	const float supply = (float)SENSOR_SUPPLY_MV;

	const float vmin = supply * (g / (r + g)) * (p / (p + f + (r * g) / (r + g)));
	const float vmax = supply * (p / (p + f));
	const float margin = (float)SPEED_MAPPING_MARGIN_PERCENT / 100.0f;
	const float span = vmax - vmin;

	speed_threshold_low_mV = vmin + margin * span;
	speed_threshold_high_mV = vmax - margin * span;
}

static uint16_t App_speedFromVoltage(uint32_t voltage_mV) {
	if ((float)voltage_mV <= speed_threshold_low_mV) {
		return 0;
	}
	if ((float)voltage_mV >= speed_threshold_high_mV) {
		return SPEED_MAX_KMH;
	}
	const float fraction = ((float)voltage_mV - speed_threshold_low_mV)
		/ (speed_threshold_high_mV - speed_threshold_low_mV);
	return (uint16_t)(fraction * (float)SPEED_MAX_KMH + 0.5f);
}

static void App_sendRoadCalib(bool is_calib, bool zero_confirmed, bool sweep_active,
		bool step_confirmed, uint16_t zero_adc) {
	CAN_Protocol_RoadCalibData data;
	data.is_calib = is_calib;
	data.is_zero_confirmed = zero_confirmed;
	data.steer_sweep_active = sweep_active;
	data.step_confirmed = step_confirmed;
	data.position_adc = position_raw;
	data.zero_adc = zero_adc;

	CAN_Frame frame;
	CAN_Protocol_EncodeRoadCalib(&data, &frame);
	(void)CAN_Send(&frame);
}

static void App_sendRoadFeedback(void) {
	const int32_t position_rel_mdeg = position_abs_mdeg - zero_mdeg;
	const int32_t wheel_mdeg = Kinematics_motorToWheelMdeg(position_rel_mdeg);

	CAN_Protocol_RoadFeedbackData data;
	if (wheel_mdeg >= 0) {
		data.actual_angle_deci_deg = (int16_t)((wheel_mdeg + 50) / 100);
	} else {
		data.actual_angle_deci_deg = (int16_t)((wheel_mdeg - 50) / 100);
	}
	data.vehicle_speed_kmh = speed_kmh;
	data.actuator_fault = actuator_fault_latched;
	data.interlock_ok = interlock_ok;
	data.speed_valid = speed_valid;
	data.need_calib = need_calib;
	data.position_valid = position_valid;
	data.need_settings = need_settings;
	data.motor_supply_low = motor_supply_low_latched;
	data.motor_voltage_decivolt = motor_supply_decivolt;

	CAN_Frame frame;
	CAN_Protocol_EncodeRoadFeedback(&data, &frame);
	(void)CAN_Send(&frame);
}

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

static void App_calibEnter(void) {
	calib_active = true;
	calib_state = CALIB_CENTERING;
	need_calib = true;
	candidate_zero_valid = false;
	candidate_zero_raw = 0;
	candidate_zero_mdeg = 0;
	sweep_success = false;
	step_remaining_ticks = 0;
	MotorControl_reset();
	App_sendRoadCalib(true, false, false, false, 0);
}

static void App_calibExit(void) {
	if (sweep_success && candidate_zero_valid) {
		zero_mdeg = candidate_zero_mdeg;
		need_calib = false;
	}
	calib_active = false;
	calib_state = CALIB_IDLE;
	candidate_zero_valid = false;
	candidate_zero_raw = 0;
	candidate_zero_mdeg = 0;
	sweep_success = false;
	step_remaining_ticks = 0;
	MotorControl_reset();
	App_sendRoadCalib(false, false, false, false, 0);
}

static void App_calibRequestStep(int8_t direction) {
	if (calib_state == CALIB_STEP || calib_state == CALIB_SWEEP) {
		return;
	}
	step_direction = direction;
	step_remaining_ticks = step_duration_ms;
	calib_state = CALIB_STEP;
}

static void App_calibConfirmZero(void) {
	if (calib_state == CALIB_SWEEP || !position_valid) {
		return;
	}
	bool in_range = false;
	const float fraction = App_positionFraction(position_raw, &in_range);
	if (!in_range) {
		return;
	}
	candidate_zero_raw = position_raw;
	candidate_zero_mdeg = App_positionFromFraction(fraction);
	candidate_zero_valid = true;
	sweep_success = false;
	calib_state = CALIB_CENTERING;
	App_sendRoadCalib(true, true, false, false, 0);
}

static void App_calibStartSweep(void) {
	if (calib_state == CALIB_STEP) {
		return;
	}
	if (!candidate_zero_valid || !position_valid) {
		App_sendRoadCalib(true, false, false, false, 0);
		return;
	}
	sweep_success = false;
	sweep_elapsed_ticks = 0;
	calib_state = CALIB_SWEEP;
	MotorControl_reset();
}

static int32_t App_sweepTargetMdeg(uint32_t elapsed_ms) {
	if (elapsed_ms >= APP_SWEEP_TOTAL_MS) {
		return 0;
	}
	const int32_t max_mdeg = (int32_t)max_road_deci_deg * 100;
	const uint32_t quarter = APP_SWEEP_TOTAL_MS / 4;
	const uint32_t half = APP_SWEEP_TOTAL_MS / 2;

	if (elapsed_ms < quarter) {
		return (int32_t)(((int64_t)max_mdeg * elapsed_ms) / quarter);
	}
	if (elapsed_ms < quarter + half) {
		return max_mdeg - (int32_t)(((int64_t)2 * max_mdeg * (elapsed_ms - quarter)) / half);
	}
	const uint32_t last = APP_SWEEP_TOTAL_MS - quarter - half;
	const uint32_t elapsed = elapsed_ms - quarter - half;
	return (int32_t)(-((int64_t)max_mdeg) + ((int64_t)max_mdeg * elapsed) / last);
}

static void App_calibSweepTick(void) {
	if (	!position_valid					||	// Position reading must be usable
			!interlock_ok						||	// Interlock must be closed
			actuator_fault_latched			||	// Driver fault stops the sweep
			motor_supply_low_latched) {			// Motor supply must be present
		DRV8874_brake(&driver);
		calib_state = CALIB_CENTERING;
		sweep_success = false;
		App_sendRoadCalib(true, false, false, false, 0);
		return;
	}

	const int32_t wheel_target_mdeg = App_sweepTargetMdeg(sweep_elapsed_ticks);
	const int32_t motor_target_mdeg = Kinematics_wheelToMotorMdeg(wheel_target_mdeg);
	const int32_t position_rel_mdeg = position_abs_mdeg - candidate_zero_mdeg;
	const int16_t duty = MotorControl_update(position_rel_mdeg, motor_target_mdeg);
	DRV8874_setDutyCycle(&driver, (int16_t)(MOTOR_SIGN * duty));

	sweep_elapsed_ticks++;
	if (sweep_elapsed_ticks >= APP_SWEEP_TOTAL_MS + APP_SWEEP_HOLD_MS) {
		DRV8874_brake(&driver);
		calib_state = CALIB_CENTERING;
		sweep_success = true;
		App_sendRoadCalib(true, false, false, false, candidate_zero_raw);
	}
}

static void App_calibTick(void) {
	switch (calib_state) {
	case CALIB_STEP:
		if (step_remaining_ticks > 0) {
			DRV8874_setDutyCycle(&driver, (int16_t)(MOTOR_SIGN * step_direction * 1000));
			step_remaining_ticks--;
		} else {
			DRV8874_brake(&driver);
			calib_state = CALIB_CENTERING;
			App_sendRoadCalib(true, false, false, true, 0);
		}
		break;

	case CALIB_SWEEP:
		App_calibSweepTick();
		break;

	default:
		DRV8874_brake(&driver);
		break;
	}
}

// =========================================================================
// ----------------------------- CAN HANDLING ------------------------------
// =========================================================================

static void App_handleHumanCalib(const CAN_Protocol_HumanCalibData* data) {
	if (!data->is_calib_active) {
		if (calib_active) {
			App_calibExit();
		}
		return;
	}
	if (!calib_active) {
		if (need_settings) {
			return;
		}
		App_calibEnter();
	}
	if (data->request_step_rx) {
		App_calibRequestStep(1);
	}
	if (data->request_step_lx) {
		App_calibRequestStep(-1);
	}
	if (data->is_zero_confirmed) {
		App_calibConfirmZero();
	}
	if (data->start_steer_sweep) {
		App_calibStartSweep();
	}
}

static void App_handleHumanSetCalib(const CAN_Protocol_HumanSetCalibData* data) {
	if (calib_active || data->zero_adc > APP_ADC_MAX_RAW) {
		return;
	}
	bool in_range = false;
	const float fraction = App_positionFraction(data->zero_adc, &in_range);
	if (!in_range) {
		return;
	}
	zero_mdeg = App_positionFromFraction(fraction);
	need_calib = false;
}

static void App_updateNeedSettings(void) {
	need_settings = !(control_settings_received && calib_settings_received);
}

static void App_handleHumanSettings(const CAN_Protocol_HumanSettingsData* data) {
	uint16_t current_limit_mA = data->current_limit_mA;
	if (current_limit_mA > APP_MOTOR_CURRENT_LIMIT_MAX_MA) {
		current_limit_mA = APP_MOTOR_CURRENT_LIMIT_MAX_MA;
	}
	MotorControl_setParameters(data->p, data->i, data->d, data->window);
	DRV8874_setCurrentLimit_mA(&driver, current_limit_mA);

	supply_min_decivolt = data->supply_min_decivolt;
	if (supply_min_decivolt < APP_MOTOR_SUPPLY_MIN_DV_MIN) {
		supply_min_decivolt = APP_MOTOR_SUPPLY_MIN_DV_MIN;
	}
	if (supply_min_decivolt > APP_MOTOR_SUPPLY_MIN_DV_MAX) {
		supply_min_decivolt = APP_MOTOR_SUPPLY_MIN_DV_MAX;
	}
	control_settings_received = true;
	App_updateNeedSettings();
}

static void App_handleHumanCalibSettings(const CAN_Protocol_HumanCalibSettingsData* data) {
	max_road_deci_deg = data->max_road_deci_deg;
	if (max_road_deci_deg < APP_MAX_ROAD_MIN_DECI_DEG) {
		max_road_deci_deg = APP_MAX_ROAD_MIN_DECI_DEG;
	}
	if (max_road_deci_deg > APP_MAX_ROAD_MAX_DECI_DEG) {
		max_road_deci_deg = APP_MAX_ROAD_MAX_DECI_DEG;
	}
	step_duration_ms = data->step_duration_ms;
	if (step_duration_ms == 0) {
		step_duration_ms = 1;
	}
	calib_settings_received = true;
	App_updateNeedSettings();
}

static void App_handleCan(void) {
	CAN_Message message;

	CAN_Protocol_SteeringRequestData request;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_STEERING_REQUEST, &message)	&&
			CAN_Protocol_DecodeSteeringRequest(&message.frame, &request)) {
		request_target_deci_deg = request.target_angle_deci_deg;
		request_valid = request.request_valid;
		request_time_ms = HAL_GetTick();
		request_timed_out = false;
	}

	CAN_Protocol_HumanCalibData human_calib;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_HUMAN_CALIB, &message)	&&
			CAN_Protocol_DecodeHumanCalib(&message.frame, &human_calib)) {
		App_handleHumanCalib(&human_calib);
	}

	CAN_Protocol_HumanSetCalibData set_calib;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_HUMAN_SET_CALIB, &message)	&&
			CAN_Protocol_DecodeHumanSetCalib(&message.frame, &set_calib)) {
		App_handleHumanSetCalib(&set_calib);
	}

	CAN_Protocol_HumanSettingsData settings;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_HUMAN_SETTINGS, &message)	&&
			CAN_Protocol_DecodeHumanSettings(&message.frame, &settings)) {
		App_handleHumanSettings(&settings);
	}

	CAN_Protocol_HumanCalibSettingsData calib_settings;
	if (	CAN_TakeUpdated(CAN_PROTOCOL_ID_HUMAN_CALIB_SETTINGS, &message)	&&
			CAN_Protocol_DecodeHumanCalibSettings(&message.frame, &calib_settings)) {
		App_handleHumanCalibSettings(&calib_settings);
	}
}

// =========================================================================
// ---------------------------- INPUT AND TICK -----------------------------
// =========================================================================

static void App_updateInputs(void) {
	ADC_Sample sample;

	if (ADC_getLatest(&position_signal, &sample)) {
		position_raw = (uint16_t)sample.raw;
		position_valid = sample.voltage_mV >= POSITION_ADC_MIN_VALID_MV;
		const float fraction = App_positionFraction(sample.raw, NULL);
		position_abs_mdeg = App_positionFromFraction(fraction);
		controlUpdateNeeded = true;
	}
	if (ADC_getLatest(&speed_signal, &sample)) {
		speed_valid = sample.voltage_mV >= SPEED_ADC_MIN_VALID_MV;
		if (speed_valid) {
			speed_kmh = App_speedFromVoltage(sample.voltage_mV);
		}
	}
	if (ADC_getLatest(&motor_supply_signal, &sample)) {
		motor_supply_voltage_mV = sample.voltage_mV;
		motor_supply_valid = true;
		motor_supply_decivolt = (uint16_t)((sample.voltage_mV + 50) / 100);
		if (sample.voltage_mV < (uint32_t)supply_min_decivolt * 100) {
			motor_supply_low_latched = true;
		}
	}
}

static void App_checkLatchReset(void) {
	if (calib_active || request_valid) {
		return;
	}
	if (	actuator_fault_latched	&&
			HAL_GPIO_ReadPin(DRV8874_FAULT_PORT, DRV8874_FAULT_PIN) == GPIO_PIN_SET) {
		actuator_fault_latched = false;
	}
	if (	motor_supply_low_latched				&&
			motor_supply_valid							&&
			motor_supply_voltage_mV >= (uint32_t)supply_min_decivolt * 100) {
		motor_supply_low_latched = false;
	}
}

static void App_controlTick(void) {
	interlock_ok = HAL_GPIO_ReadPin(INTERLOCK_RELAY_CMD_GPIO_Port,
			INTERLOCK_RELAY_CMD_Pin) == GPIO_PIN_SET;
	if (!request_timed_out &&
			(uint32_t)(HAL_GetTick() - request_time_ms) > APP_REQUEST_TIMEOUT_MS) {
		request_timed_out = true;
	}
	App_checkLatchReset();

	if (calib_active) {
		motor_control_active = true;
		App_calibTick();
		return;
	}
	motor_control_active = false;

	if (	!position_valid				||	// Position reading must be usable
			!interlock_ok					||	// Interlock must be closed
			actuator_fault_latched		||	// Driver protection latched
			motor_supply_low_latched		||	// Motor supply below threshold
			need_calib					||	// No valid calibration
			need_settings				||	// No valid settings
			!request_valid				||	// Human Side does not allow steering
			request_timed_out) {				// Steering Request missing
		DRV8874_coast(&driver);
		MotorControl_reset();
		return;
	}

	int32_t wheel_target_mdeg = (int32_t)request_target_deci_deg * 100;
	if (wheel_target_mdeg > APP_TARGET_MAX_WHEEL_MDEG) {
		wheel_target_mdeg = APP_TARGET_MAX_WHEEL_MDEG;
	}
	if (wheel_target_mdeg < -APP_TARGET_MAX_WHEEL_MDEG) {
		wheel_target_mdeg = -APP_TARGET_MAX_WHEEL_MDEG;
	}
	const int32_t motor_target_mdeg = Kinematics_wheelToMotorMdeg(wheel_target_mdeg);
	const int32_t position_rel_mdeg = position_abs_mdeg - zero_mdeg;
	const int16_t duty = MotorControl_update(position_rel_mdeg, motor_target_mdeg);
	DRV8874_setDutyCycle(&driver, (int16_t)(MOTOR_SIGN * duty));
	motor_control_active = true;
}

// =========================================================================
// ------------------------------- PERIODIC --------------------------------
// =========================================================================

static void App_periodic(void) {
	const uint32_t now = HAL_GetTick();
	if ((int32_t)(now - next_feedback_ms) < 0) {
		return;
	}
	next_feedback_ms = now + APP_FEEDBACK_PERIOD_MS;
	App_sendRoadFeedback();
	if (calib_active && calib_state == CALIB_SWEEP) {
		App_sendRoadCalib(true, false, true, false, 0);
	}
}

static void App_updateLeds(void) {
	const bool alive = ((HAL_GetTick() / APP_LED_BLINK_HALF_PERIOD_MS) % 2) == 0;
	const bool fault =	actuator_fault_latched	||
						motor_supply_low_latched	||
						!interlock_ok				||
						!position_valid;
	const bool motor_enable = calib_active || motor_control_active;

	if (alive) {
		HAL_GPIO_WritePin(LED_ALIVE_GPIO_Port, LED_ALIVE_Pin, GPIO_PIN_SET);
	} else {
		HAL_GPIO_WritePin(LED_ALIVE_GPIO_Port, LED_ALIVE_Pin, GPIO_PIN_RESET);
	}
	if (fault) {
		HAL_GPIO_WritePin(LED_FAULT_GPIO_Port, LED_FAULT_Pin, GPIO_PIN_SET);
	} else {
		HAL_GPIO_WritePin(LED_FAULT_GPIO_Port, LED_FAULT_Pin, GPIO_PIN_RESET);
	}
	if (motor_enable) {
		HAL_GPIO_WritePin(LED_MOTOR_ENABLE_GPIO_Port, LED_MOTOR_ENABLE_Pin, GPIO_PIN_SET);
	} else {
		HAL_GPIO_WritePin(LED_MOTOR_ENABLE_GPIO_Port, LED_MOTOR_ENABLE_Pin, GPIO_PIN_RESET);
	}
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void App_Init(void) {
	position_raw = 0;
	position_valid = false;
	position_abs_mdeg = 0;
	controlUpdateNeeded = false;

	speed_valid = false;
	speed_kmh = 0;
	App_speedThresholdsInit();

	motor_supply_voltage_mV = 0;
	motor_supply_valid = false;
	motor_supply_decivolt = 0;
	motor_supply_low_latched = false;
	supply_min_decivolt = APP_MOTOR_SUPPLY_MIN_DEFAULT_DV;

	interlock_ok = HAL_GPIO_ReadPin(INTERLOCK_RELAY_CMD_GPIO_Port,
			INTERLOCK_RELAY_CMD_Pin) == GPIO_PIN_SET;
	actuator_fault_latched = false;

	request_target_deci_deg = 0;
	request_valid = false;
	request_time_ms = 0;
	request_timed_out = true;

	control_settings_received = false;
	calib_settings_received = false;
	need_settings = true;
	max_road_deci_deg = APP_MAX_ROAD_DEFAULT_DECI_DEG;
	step_duration_ms = APP_STEP_DURATION_DEFAULT_MS;

	need_calib = true;
	zero_mdeg = 0;
	calib_active = false;
	calib_state = CALIB_IDLE;
	candidate_zero_valid = false;
	candidate_zero_raw = 0;
	candidate_zero_mdeg = 0;
	sweep_success = false;
	step_direction = 0;
	step_remaining_ticks = 0;
	sweep_elapsed_ticks = 0;

	motor_control_active = false;
	next_feedback_ms = 0;

	DRV8874_init(&driver, DRV8874_CONTROL_IN_IN, DRV8874_PWM_OFF_COAST,
			APP_MOTOR_CURRENT_LIMIT_DEFAULT_MA);
	DRV8874_wake(&driver);
	MotorControl_init();
}

void App_Process(void) {
	CAN_Process();
	App_handleCan();
	App_updateInputs();
	if (controlUpdateNeeded) {
		controlUpdateNeeded = false;
		App_controlTick();
	}
	App_periodic();
	App_updateLeds();
}

void App_faultInterrupt(void) {
	actuator_fault_latched = true;
}
