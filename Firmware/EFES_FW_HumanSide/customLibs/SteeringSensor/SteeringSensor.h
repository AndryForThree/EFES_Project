// Steering sensor calibration library
// Author: EFES project
// Capture the mechanical zero, then sweep once between the two stops

#ifndef STEERING_SENSOR_H
#define STEERING_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

#define STEERING_SENSOR_DIE_COUNT			2
#define STEERING_SENSOR_CALIBRATION_SAMPLES	360

typedef enum {
	STEERING_SENSOR_IDLE,
	STEERING_SENSOR_WAIT_ZERO,
	STEERING_SENSOR_CAPTURE_ZERO,
	STEERING_SENSOR_WAIT_SWEEP,
	STEERING_SENSOR_SWEEP,
	STEERING_SENSOR_FIT_PENDING,
	STEERING_SENSOR_CALIBRATION_READY,
	STEERING_SENSOR_CALIBRATION_FAILED
} SteeringSensor_State;

typedef struct {
	uint16_t cos_adc;
	uint16_t sin_adc;
} SteeringSensor_Sample;

typedef struct {
	double	center_cos;
	double	center_sin;
	double	cos_from_cos;
	double	cos_from_sin;
	double	sin_from_cos;
	double	sin_from_sin;
	double	zero_angle_rad;
	int8_t	angle_sign;	// Apply after subtracting the zero angle
} SteeringSensor_Correction;

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

// True once the FPGA can supply the raw samples needed for calibration
bool SteeringSensor_calibrationAvailable(void);

// The sweep direction is relative to the positive steering direction
bool SteeringSensor_startCalibration(bool sweep_is_positive);

// Confirm the mechanical zero, the start stop or the end stop
bool SteeringSensor_confirmCalibration(void);
void SteeringSensor_cancelCalibration(void);

// Supply a fresh pair of readings for both dies after a sensor read completes
bool SteeringSensor_addSample(const SteeringSensor_Sample* samples);

// Call from the main loop to fit both dies after the sweep ends
void SteeringSensor_process(void);

// =========================================================================
// ------------------------- STATUS AND CORRECTIONS ------------------------
// =========================================================================

SteeringSensor_State SteeringSensor_getState(void);

// Copy the correction for one die once both fits succeed
bool SteeringSensor_getCorrection(uint8_t die, SteeringSensor_Correction* correction);

#endif
