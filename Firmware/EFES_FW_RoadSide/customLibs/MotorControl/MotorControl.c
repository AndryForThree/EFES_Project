#include "MotorControl.h"

#include <stdbool.h>
#include <stddef.h>

_Noreturn void Error_Handler(void);

#define MOTOR_CONTROL_DT_S				0.001f
#define MOTOR_CONTROL_OUTPUT_MAX_PERMILLE	1000

static bool initialized;
static float pGain;				// permille per degree
static float iGain;				// permille per degree-second
static float dGain;				// permille per degree per second
static uint32_t derivativeWindow;
static float derivativeBuffer[MOTOR_CONTROL_DERIVATIVE_WINDOW_MAX];
static float derivativeSum;
static uint32_t derivativeIndex;
static uint32_t derivativeCount;
static float previousErrorDeg;
static bool hasPreviousError;
static float integralPermille;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static float MotorControl_saturateFloat(float value, float min, float max) {
	if (value < min) {
		return min;
	}
	if (value > max) {
		return max;
	}
	return value;
}

static int32_t MotorControl_saturateInt(int32_t value, int32_t min, int32_t max) {
	if (value < min) {
		return min;
	}
	if (value > max) {
		return max;
	}
	return value;
}

static void MotorControl_clearDerivative(void) {
	derivativeSum = 0.0f;
	derivativeIndex = 0;
	derivativeCount = 0;
	for (uint32_t i = 0; i < MOTOR_CONTROL_DERIVATIVE_WINDOW_MAX; i++) {
		derivativeBuffer[i] = 0.0f;
	}
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void MotorControl_init(void) {
	if (initialized) {
		return;
	}

	initialized = true;
	pGain = (float)MOTOR_CONTROL_P_DEFAULT;
	iGain = (float)MOTOR_CONTROL_I_DEFAULT;
	dGain = (float)MOTOR_CONTROL_D_DEFAULT;
	derivativeWindow = MOTOR_CONTROL_DERIVATIVE_WINDOW_DEFAULT;
	integralPermille = 0.0f;
	previousErrorDeg = 0.0f;
	hasPreviousError = false;
	MotorControl_clearDerivative();
}

void MotorControl_setParameters(int32_t p, int32_t i, int32_t d, int32_t window) {
	if (!initialized) {
		Error_Handler();
	}

	p = MotorControl_saturateInt(p, 0, MOTOR_CONTROL_P_MAX);
	i = MotorControl_saturateInt(i, 0, MOTOR_CONTROL_I_MAX);
	d = MotorControl_saturateInt(d, 0, MOTOR_CONTROL_D_MAX);
	window = MotorControl_saturateInt(window, MOTOR_CONTROL_DERIVATIVE_WINDOW_MIN,
		MOTOR_CONTROL_DERIVATIVE_WINDOW_MAX);

	pGain = (float)p;
	iGain = (float)i;
	dGain = (float)d;
	derivativeWindow = (uint32_t)window;
	integralPermille = MotorControl_saturateFloat(integralPermille,
		-(float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE, (float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE);
	MotorControl_clearDerivative();
}

void MotorControl_reset(void) {
	if (!initialized) {
		Error_Handler();
	}

	integralPermille = 0.0f;
	previousErrorDeg = 0.0f;
	hasPreviousError = false;
	MotorControl_clearDerivative();
}

int16_t MotorControl_update(int32_t position_mdeg, int32_t target_mdeg) {
	if (!initialized) {
		Error_Handler();
	}

	const float errorDeg = (float)(target_mdeg - position_mdeg) / 1000.0f;

	// Derivative of the error, averaged over the last samples to filter steps and noise
	float derivativeRaw = 0.0f;
	if (hasPreviousError) {
		derivativeRaw = (errorDeg - previousErrorDeg) / MOTOR_CONTROL_DT_S;
	}
	hasPreviousError = true;
	previousErrorDeg = errorDeg;

	derivativeSum -= derivativeBuffer[derivativeIndex];
	derivativeBuffer[derivativeIndex] = derivativeRaw;
	derivativeSum += derivativeRaw;
	derivativeIndex++;
	if (derivativeIndex >= derivativeWindow) {
		derivativeIndex = 0;
	}
	if (derivativeCount < derivativeWindow) {
		derivativeCount++;
	}
	const float derivativeFiltered = derivativeSum / (float)derivativeCount;

	const float proportional = pGain * errorDeg;
	const float derivative = dGain * derivativeFiltered;

	// Integral is clamped to full scale on its own
	float proposedIntegral = integralPermille + iGain * errorDeg * MOTOR_CONTROL_DT_S;
	proposedIntegral = MotorControl_saturateFloat(proposedIntegral,
		-(float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE, (float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE);

	float command = proportional + proposedIntegral + derivative;
	// Freeze the integral when the command saturates in the same direction as the error
	if (	(command > (float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE	&&	// Command saturated high
			errorDeg > 0.0f)									||
			(command < -(float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE	&&	// Command saturated low
			errorDeg < 0.0f)) {
		command = proportional + integralPermille + derivative;
	} else {
		integralPermille = proposedIntegral;
	}

	command = MotorControl_saturateFloat(command,
		-(float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE, (float)MOTOR_CONTROL_OUTPUT_MAX_PERMILLE);

	if (command >= 0.0f) {
		return (int16_t)(command + 0.5f);
	}
	return (int16_t)(command - 0.5f);
}
