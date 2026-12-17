// Motor control PID library
// Author: Andrea Viola
// Initialize the library, set the parameters, then call update at 1 kHz while control is active

#ifndef MOTOR_CONTROL_H_
#define MOTOR_CONTROL_H_

#include <stdint.h>

// =========================================================================
// --------------------- Parameters, defaults and ranges -------------------
// =========================================================================

// Gains use angles in motor degrees; the output is a duty cycle in permille
#define MOTOR_CONTROL_P_DEFAULT				200		// permille per degree
#define MOTOR_CONTROL_I_DEFAULT				0		// permille per degree-second
#define MOTOR_CONTROL_D_DEFAULT				4		// permille per degree per second
#define MOTOR_CONTROL_DERIVATIVE_WINDOW_DEFAULT	10	// Samples in the derivative moving average

#define MOTOR_CONTROL_P_MAX					1000	// permille per degree
#define MOTOR_CONTROL_I_MAX					10000	// permille per degree-second
#define MOTOR_CONTROL_D_MAX					50		// permille per degree per second
#define MOTOR_CONTROL_DERIVATIVE_WINDOW_MIN	1		// Samples in the derivative moving average
#define MOTOR_CONTROL_DERIVATIVE_WINDOW_MAX	100		// Samples in the derivative moving average

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================

void	MotorControl_init			(void);

// Gains and window are saturated to the allowed ranges; negative values become 0
// The derivative moving average restarts
void	MotorControl_setParameters	(int32_t p, int32_t i, int32_t d, int32_t window);

// Zero the internal state, call when the motor control is not active
void	MotorControl_reset			(void);

// =========================================================================
// ------------------------------ UPDATE -----------------------------------
// =========================================================================

// Run one control step with dt = 1 ms; angles in millidegrees, return duty in permille
int16_t	MotorControl_update			(int32_t position_mdeg, int32_t target_mdeg);

#endif // MOTOR_CONTROL_H_
