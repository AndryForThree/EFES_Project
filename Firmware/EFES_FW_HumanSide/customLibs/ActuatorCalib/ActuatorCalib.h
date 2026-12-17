// Actuator calibration library
// Author: EFES project
// Run the Road Side calibration over CAN and keep the active calibration in RAM

#ifndef ACTUATOR_CALIB_H
#define ACTUATOR_CALIB_H

#include <stdbool.h>
#include <stdint.h>

#define ACTUATOR_CALIB_ADC_MAX		4095
#define ACTUATOR_CALIB_SET_PERIOD_MS	100

typedef enum {
	ACTUATOR_CALIB_IDLE,
	ACTUATOR_CALIB_WAIT_CALIB,
	ACTUATOR_CALIB_CENTERING,
	ACTUATOR_CALIB_WAIT_ZERO,
	ACTUATOR_CALIB_SWEEP,
	ACTUATOR_CALIB_READY,
	ACTUATOR_CALIB_FAILED
} ActuatorCalib_State;

typedef enum {
	ACTUATOR_CALIB_FAILURE_NONE,
	ACTUATOR_CALIB_FAILURE_ACTUATOR,
	ACTUATOR_CALIB_FAILURE_INTERLOCK,
	ACTUATOR_CALIB_FAILURE_POSITION
} ActuatorCalib_Failure;

typedef struct {
	bool		isValid;
	uint16_t	zero_adc;
} ActuatorCalib_Calib;

typedef struct {
	bool	valid;				// Road Feedback has been received
	bool	need_calib;			// Road Side has no valid calibration
	bool	actuator_fault;		// Road Side actuator fault
	bool	interlock_ok;		// Interlock closed
	bool	position_valid;		// Road Side position reading is plausible
} ActuatorCalib_RoadStatus;

void	ActuatorCalib_init		(void);
void	ActuatorCalib_process	(void);

// =========================================================================
// ------------------------------ CALIBRATION ------------------------------
// =========================================================================

void	ActuatorCalib_startCalib	(void);
void	ActuatorCalib_requestStepRX	(void);
void	ActuatorCalib_requestStepLX	(void);
void	ActuatorCalib_confirmZero	(void);
void	ActuatorCalib_retry			(void);
void	ActuatorCalib_exit			(void);

ActuatorCalib_State		ActuatorCalib_getState		(void);
ActuatorCalib_Failure	ActuatorCalib_getFailure	(void);
uint16_t				ActuatorCalib_getPositionAdc(void);

// =========================================================================
// --------------------------- CALIBRATION SET -----------------------------
// =========================================================================

// Store the active calibration; retransmitted to the Road Side while needCalib is true
void	ActuatorCalib_setCalib	(const ActuatorCalib_Calib* calib);
void	ActuatorCalib_getCalib	(ActuatorCalib_Calib* calib);

// =========================================================================
// ----------------------------- ROAD STATUS -------------------------------
// =========================================================================

// Copy the Road Feedback data used by the calibration state machine
void	ActuatorCalib_updateRoadStatus	(const ActuatorCalib_RoadStatus* status);

#endif
