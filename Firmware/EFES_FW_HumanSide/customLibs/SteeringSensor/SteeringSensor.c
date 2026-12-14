#include "SteeringSensor.h"
#include "EllipseFit_double.h"

#include <math.h>
#include <stddef.h>

#define STEERING_SENSOR_ADC_MAX		1023
#define STEERING_SENSOR_FIT_MIN_SAMPLES	5

typedef struct {
	SteeringSensor_Sample		zero;
	int32_t						cos_samples[STEERING_SENSOR_CALIBRATION_SAMPLES];
	int32_t						sin_samples[STEERING_SENSOR_CALIBRATION_SAMPLES];
	SteeringSensor_Correction	correction;
} SteeringSensor_Die;

static SteeringSensor_Die dies[STEERING_SENSOR_DIE_COUNT];
static SteeringSensor_State state;
static int16_t sample_count;
static bool sweep_is_positive;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

// Closing the sweep gives a signed area that follows the direction of rotation
static int32_t SteeringSensor_sweepArea(const SteeringSensor_Die* die) {
	int32_t area = 0;
	int16_t previous = sample_count - 1;
	for (int16_t i = 0; i < sample_count; i++) {
		area += die->cos_samples[previous] * die->sin_samples[i] -
			die->sin_samples[previous] * die->cos_samples[i];
		previous = i;
	}
	return area;
}

static bool SteeringSensor_fit(SteeringSensor_Die* die) {
	const int32_t area = SteeringSensor_sweepArea(die);
	if (area == 0) {
		return false;
	}

	EllipseDouble fit = FitEllipse_double(die->cos_samples, die->sin_samples, sample_count);
	if (!fit.isValid				||	// The solver must return an ellipse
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
	SteeringSensor_Correction* correction = &die->correction;
	correction->center_cos = fit.centerX;
	correction->center_sin = fit.centerY;
	correction->cos_from_cos = rotation_cos / fit.xAxis;
	correction->cos_from_sin = rotation_sin / fit.xAxis;
	correction->sin_from_cos = -rotation_sin / fit.yAxis;
	correction->sin_from_sin = rotation_cos / fit.yAxis;

	const double zero_cos = die->zero.cos_adc - correction->center_cos;
	const double zero_sin = die->zero.sin_adc - correction->center_sin;
	const double u = correction->cos_from_cos * zero_cos + correction->cos_from_sin * zero_sin;
	const double v = correction->sin_from_cos * zero_cos + correction->sin_from_sin * zero_sin;
	if (!isfinite(u)			||	// The corrected zero must be finite
		!isfinite(v)			||	// The corrected zero must be finite
		(u == 0.0 && v == 0.0)) {	// The zero angle needs a direction
		return false;
	}
	correction->zero_angle_rad = atan2(v, u);
	if ((area > 0) == sweep_is_positive) {
		correction->angle_sign = 1;
	} else {
		correction->angle_sign = -1;
	}
	return true;
}

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

bool SteeringSensor_calibrationAvailable(void) {
	// The current FPGA design has no steering sample interface
	return false;
}

bool SteeringSensor_startCalibration(bool positive_direction) {
	if (state != STEERING_SENSOR_IDLE				&&	// A new calibration can start when idle
		state != STEERING_SENSOR_CALIBRATION_READY	&&	// A completed calibration can be repeated
		state != STEERING_SENSOR_CALIBRATION_FAILED) {	// A failed calibration can be retried
		return false;
	}

	sample_count = 0;
	sweep_is_positive = positive_direction;
	state = STEERING_SENSOR_WAIT_ZERO;
	return true;
}

bool SteeringSensor_confirmCalibration(void) {
	switch (state) {
		case STEERING_SENSOR_WAIT_ZERO:
			state = STEERING_SENSOR_CAPTURE_ZERO;
			return true;
		case STEERING_SENSOR_WAIT_SWEEP:
			state = STEERING_SENSOR_SWEEP;
			return true;
		case STEERING_SENSOR_SWEEP:
			state = STEERING_SENSOR_FIT_PENDING;
			return true;
		default:
			return false;
	}
}

void SteeringSensor_cancelCalibration(void) {
	state = STEERING_SENSOR_IDLE;
}

bool SteeringSensor_addSample(const SteeringSensor_Sample* samples) {
	if (samples == NULL								||	// Both dies must be present
		(state != STEERING_SENSOR_CAPTURE_ZERO &&		// Accept samples when capturing zero
		 state != STEERING_SENSOR_SWEEP)) {				// Or during the sweep
		return false;
	}

	for (uint8_t i = 0; i < STEERING_SENSOR_DIE_COUNT; i++) {
		if (samples[i].cos_adc > STEERING_SENSOR_ADC_MAX	||	// Cosine must fit in 10 bits
			samples[i].sin_adc > STEERING_SENSOR_ADC_MAX) {		// Sine must fit in 10 bits
			state = STEERING_SENSOR_CALIBRATION_FAILED;
			return false;
		}
	}

	if (state == STEERING_SENSOR_CAPTURE_ZERO) {
		for (uint8_t i = 0; i < STEERING_SENSOR_DIE_COUNT; i++) {
			dies[i].zero.cos_adc = samples[i].cos_adc;
			dies[i].zero.sin_adc = samples[i].sin_adc;
		}
		state = STEERING_SENSOR_WAIT_SWEEP;
		return true;
	}

	if (sample_count == STEERING_SENSOR_CALIBRATION_SAMPLES) {
		state = STEERING_SENSOR_CALIBRATION_FAILED;
		return false;
	}
	for (uint8_t i = 0; i < STEERING_SENSOR_DIE_COUNT; i++) {
		dies[i].cos_samples[sample_count] = samples[i].cos_adc;
		dies[i].sin_samples[sample_count] = samples[i].sin_adc;
	}
	sample_count++;
	return true;
}

void SteeringSensor_process(void) {
	if (state != STEERING_SENSOR_FIT_PENDING) {
		return;
	}
	if (sample_count < STEERING_SENSOR_FIT_MIN_SAMPLES) {
		state = STEERING_SENSOR_CALIBRATION_FAILED;
		return;
	}
	for (uint8_t i = 0; i < STEERING_SENSOR_DIE_COUNT; i++) {
		if (!SteeringSensor_fit(&dies[i])) {
			state = STEERING_SENSOR_CALIBRATION_FAILED;
			return;
		}
	}
	state = STEERING_SENSOR_CALIBRATION_READY;
}

// =========================================================================
// ------------------------- STATUS AND CORRECTIONS ------------------------
// =========================================================================

SteeringSensor_State SteeringSensor_getState(void) {
	return state;
}

bool SteeringSensor_getCorrection(uint8_t die, SteeringSensor_Correction* correction) {
	if (correction == NULL								||	// A result destination is required
		die >= STEERING_SENSOR_DIE_COUNT					||	// The die index must be valid
		state != STEERING_SENSOR_CALIBRATION_READY) {		// Both fits must succeed first
		return false;
	}
	*correction = dies[die].correction;
	return true;
}
