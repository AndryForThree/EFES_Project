// Steering sensor calib library
// Author: EFES project
// Run the calib procedure on the FPGA and keep the active set in RAM

#ifndef STEERING_SENSOR_H
#define STEERING_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

// Set to 1 to run without the steering sensor hardware
#define STEERING_SENSOR_DISABLED 1

#define STEERING_SENSOR_DIE_COUNT			2
#define STEERING_SENSOR_CALIB_SAMPLES	360
#define STEERING_SENSOR_MIN_SAMPLES			120
#define STEERING_SENSOR_MAX_SWEEP_MS		6000
#define STEERING_SENSOR_CALIB_START_DELAY_MS	17
#define STEERING_SENSOR_SAMPLE_PERIOD_MS	1
#define STEERING_SENSOR_STALE_MS		((STEERING_SENSOR_SAMPLE_PERIOD_MS * 5 + 1) / 2)
#define STEERING_SENSOR_SPI_MAX_KHZ			1313	// 1.3125 MHz with SPI3 /128 at 168 MHz APB1

typedef enum {
	STEERING_SENSOR_IDLE,
	STEERING_SENSOR_WAIT_ZERO,
	STEERING_SENSOR_CAPTURE_ZERO,
	STEERING_SENSOR_WAIT_LEFT_STOP,
	STEERING_SENSOR_WAIT_SWEEP_START,
	STEERING_SENSOR_SWEEP,
	STEERING_SENSOR_ANALYSING,
	STEERING_SENSOR_CALIB_READY,
	STEERING_SENSOR_CALIB_FAILED
} SteeringSensor_CalibState;

typedef enum {
	STEERING_SENSOR_FAILURE_NONE,
	STEERING_SENSOR_FAILURE_TOO_FEW_SAMPLES,
	STEERING_SENSOR_FAILURE_JUMP_TOO_LARGE,
	STEERING_SENSOR_FAILURE_FIT_INVALID,
	STEERING_SENSOR_FAILURE_SWEEP_TIMEOUT
} SteeringSensor_Failure;

typedef struct {
	int32_t	center_cos;		// ADC counts times 2^16
	int32_t	center_sin;
	int32_t	m00;			// Coefficient times 2^24
	int32_t	m01;
	int32_t	m10;
	int32_t	m11;
	int8_t	direction;		// +1 if the phase grows from left to right, -1 if it decreases
} SteeringSensor_DieFit;

typedef struct {
	bool					isValid;
	SteeringSensor_DieFit	fit[STEERING_SENSOR_DIE_COUNT];
	int32_t					zero[STEERING_SENSOR_DIE_COUNT];	// Radians times 2^16
} SteeringSensor_Calib;

typedef enum {
	STEERING_SENSOR_SAMPLE_OK,
	STEERING_SENSOR_SAMPLE_CHANNEL_A_INVALID,
	STEERING_SENSOR_SAMPLE_CHANNEL_B_INVALID,
	STEERING_SENSOR_SAMPLE_BOTH_CHANNELS_INVALID,
	STEERING_SENSOR_SAMPLE_PLAUSIBILITY_FAULT
} SteeringSensor_SampleState;

typedef struct {
	bool						valid;
	int16_t						channel_a_angle_deci_deg;
	int16_t						channel_b_angle_deci_deg;
	bool						channel_a_valid;
	bool						channel_b_valid;
	bool						plausibility_fault;
	uint16_t					deviation_limit_deci_deg;
	uint8_t						counter;
	uint32_t					received_at_ms;
	SteeringSensor_SampleState	state;
} SteeringSensor_Sample;



void SteeringSensor_init(void);
void SteeringSensor_process(void);

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

// Start a full calib, or only the sweep when the zero is already captured
void SteeringSensor_startCalib(void);

// Functions to communicate User operations from UI interface!
void SteeringSensor_confirmStep(void);
void SteeringSensor_leaveResult(void);

SteeringSensor_CalibState SteeringSensor_getCalibState(void);
SteeringSensor_Failure SteeringSensor_getFailure(void);

// Apply a complete calib to the FPGA using SPI polling
void SteeringSensor_setCalib(const SteeringSensor_Calib* calib);
void SteeringSensor_getCalib(SteeringSensor_Calib* calib);

// =========================================================================
// ----------------------------- NORMAL USE --------------------------------
// =========================================================================

// Send START_READING once; call after Set or when a calib becomes ready
void SteeringSensor_startReading(void);

// Latest sample read from the FPGA, updated by process every sample period
const SteeringSensor_Sample* SteeringSensor_getSample(void);

#endif
