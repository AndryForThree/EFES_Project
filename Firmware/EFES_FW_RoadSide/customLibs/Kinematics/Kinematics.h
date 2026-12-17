// Kinematics library
// Author: EFES project
// Convert between motor shaft angle and mean road wheel angle using the simulator table

#ifndef KINEMATICS_H_
#define KINEMATICS_H_

#include <stdint.h>

// =========================================================================
// ------------------------------ CONVERSIONS ------------------------------
// =========================================================================
// Angles are in millidegrees, positive is right; the table covers the full simulator range
int32_t	Kinematics_motorToWheelMdeg	(int32_t motor_mdeg);
int32_t	Kinematics_wheelToMotorMdeg	(int32_t wheel_mdeg);

#endif // KINEMATICS_H_
