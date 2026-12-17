#include "Kinematics.h"
#include "Kinematics_generated.h"

#include <stddef.h>

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static int32_t Kinematics_interpolate(int32_t value, int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
	return y0 + (int32_t)(((int64_t)(value - x0) * (y1 - y0)) / (x1 - x0));
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

int32_t Kinematics_motorToWheelMdeg(int32_t motor_mdeg) {
	if (motor_mdeg <= Kinematics_table[0].motor_mdeg) {
		return Kinematics_table[0].wheel_mdeg;
	}
	if (motor_mdeg >= Kinematics_table[KINEMATICS_POINT_COUNT - 1].motor_mdeg) {
		return Kinematics_table[KINEMATICS_POINT_COUNT - 1].wheel_mdeg;
	}

	size_t low = 0;
	size_t high = KINEMATICS_POINT_COUNT - 1;
	while (high - low > 1) {
		size_t mid = (low + high) / 2;
		if (Kinematics_table[mid].motor_mdeg <= motor_mdeg) {
			low = mid;
		} else {
			high = mid;
		}
	}
	return Kinematics_interpolate(motor_mdeg, Kinematics_table[low].motor_mdeg, Kinematics_table[low].wheel_mdeg,
			Kinematics_table[high].motor_mdeg, Kinematics_table[high].wheel_mdeg);
}

int32_t Kinematics_wheelToMotorMdeg(int32_t wheel_mdeg) {
	if (wheel_mdeg <= Kinematics_table[0].wheel_mdeg) {
		return Kinematics_table[0].motor_mdeg;
	}
	if (wheel_mdeg >= Kinematics_table[KINEMATICS_POINT_COUNT - 1].wheel_mdeg) {
		return Kinematics_table[KINEMATICS_POINT_COUNT - 1].motor_mdeg;
	}

	size_t low = 0;
	size_t high = KINEMATICS_POINT_COUNT - 1;
	while (high - low > 1) {
		size_t mid = (low + high) / 2;
		if (Kinematics_table[mid].wheel_mdeg <= wheel_mdeg) {
			low = mid;
		} else {
			high = mid;
		}
	}
	return Kinematics_interpolate(wheel_mdeg, Kinematics_table[low].wheel_mdeg, Kinematics_table[low].motor_mdeg,
			Kinematics_table[high].wheel_mdeg, Kinematics_table[high].motor_mdeg);
}
