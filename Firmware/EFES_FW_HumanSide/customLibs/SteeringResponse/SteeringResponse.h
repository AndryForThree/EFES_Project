// Steering response library
// Author: EFES project
// Compute the road wheel target from steering angle and vehicle speed

#ifndef STEERING_RESPONSE_H
#define STEERING_RESPONSE_H

#include <stdint.h>

#define STEERING_RESPONSE_SPEED_MAX_KMH	180

#define STEERING_RESPONSE_MAX_WHEEL_MIN_DECI_DEG		300
#define STEERING_RESPONSE_MAX_WHEEL_MAX_DECI_DEG		1700
#define STEERING_RESPONSE_MAX_WHEEL_DEFAULT_DECI_DEG	1700

#define STEERING_RESPONSE_MAX_ROAD_MIN_DECI_DEG		50
#define STEERING_RESPONSE_MAX_ROAD_MAX_DECI_DEG		450
#define STEERING_RESPONSE_MAX_ROAD_DEFAULT_DECI_DEG	250

#define STEERING_RESPONSE_TAU_MIN_MS		0
#define STEERING_RESPONSE_TAU_MAX_MS		1000
#define STEERING_RESPONSE_TAU_ECO_DEFAULT_MS		300
#define STEERING_RESPONSE_TAU_NORMAL_DEFAULT_MS	150
#define STEERING_RESPONSE_TAU_SPORT_DEFAULT_MS	60

typedef struct {
	int16_t		target_angle_deci_deg;	// Filtered road wheel target
	uint16_t	steering_ratio_deci;	// Nominal ratio in tenths
} SteeringResponse_Output;

// =========================================================================
// ----------------------------- INITIALIZATION ----------------------------
// =========================================================================

void SteeringResponse_init		(void);

// Seed the filter with the current target on the next update
void SteeringResponse_restart	(void);

// =========================================================================
// ------------------------------ UPDATE -----------------------------------
// =========================================================================

// Update ratio and target from the current inputs and elapsed time in ms
void SteeringResponse_update	(int16_t steering_angle_deci_deg, uint16_t vehicle_speed_kmh,
		int32_t max_wheel_deci_deg, int32_t max_road_deci_deg,
		int32_t time_constant_ms, uint32_t elapsed_ms);

// Output owned by this library, read-only for callers
const SteeringResponse_Output* SteeringResponse_getOutput(void);

#endif
