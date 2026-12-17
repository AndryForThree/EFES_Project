#include "SteeringResponse.h"

#include <math.h>
#include <stdbool.h>
#include <stddef.h>

_Noreturn void Error_Handler(void);

static bool initialized;
static bool seed_filter;
static float filter_state_deci_deg;
static SteeringResponse_Output output;

static float steering_ratio(uint16_t speed_kmh, int32_t max_wheel_deci_deg,
		int32_t max_road_deci_deg) {
	const float base_ratio = (float)max_wheel_deci_deg / (float)max_road_deci_deg;
	float speed_fraction;
	if (speed_kmh > STEERING_RESPONSE_SPEED_MAX_KMH) {
		speed_fraction = 1.0f;
	} else {
		speed_fraction = (float)speed_kmh / (float)STEERING_RESPONSE_SPEED_MAX_KMH;
	}
	return base_ratio * (1.0f + speed_fraction);
}

static void validate_config(int32_t max_wheel_deci_deg, int32_t max_road_deci_deg,
		int32_t time_constant_ms) {
	if (	max_wheel_deci_deg < STEERING_RESPONSE_MAX_WHEEL_MIN_DECI_DEG	||	// Max wheel angle below range
			max_wheel_deci_deg > STEERING_RESPONSE_MAX_WHEEL_MAX_DECI_DEG	||	// Max wheel angle above range
			max_road_deci_deg < STEERING_RESPONSE_MAX_ROAD_MIN_DECI_DEG		||	// Max road angle below range
			max_road_deci_deg > STEERING_RESPONSE_MAX_ROAD_MAX_DECI_DEG		||	// Max road angle above range
			time_constant_ms < STEERING_RESPONSE_TAU_MIN_MS				||	// Time constant below range
			time_constant_ms > STEERING_RESPONSE_TAU_MAX_MS) {				// Time constant above range
		Error_Handler();
	}
}

void SteeringResponse_init(void) {
	if (initialized) {
		return;
	}

	initialized = true;
	seed_filter = true;
	filter_state_deci_deg = 0.0f;
	output.target_angle_deci_deg = 0;
	output.steering_ratio_deci = 0;
}

void SteeringResponse_restart(void) {
	if (!initialized) {
		Error_Handler();
	}

	seed_filter = true;
}

void SteeringResponse_update(int16_t steering_angle_deci_deg, uint16_t vehicle_speed_kmh,
		int32_t max_wheel_deci_deg, int32_t max_road_deci_deg,
		int32_t time_constant_ms, uint32_t elapsed_ms) {
	if (!initialized) {
		Error_Handler();
	}
	validate_config(max_wheel_deci_deg, max_road_deci_deg, time_constant_ms);

	const float ratio = steering_ratio(vehicle_speed_kmh, max_wheel_deci_deg,
			max_road_deci_deg);
	output.steering_ratio_deci = (uint16_t)lroundf(ratio * 10.0f);

	float target_deci_deg = (float)steering_angle_deci_deg / ratio;
	const float limit_deci_deg = (float)max_road_deci_deg;
	if (target_deci_deg > limit_deci_deg) {
		target_deci_deg = limit_deci_deg;
	} else if (target_deci_deg < -limit_deci_deg) {
		target_deci_deg = -limit_deci_deg;
	}

	if (seed_filter) {
		filter_state_deci_deg = target_deci_deg;
		seed_filter = false;
	} else if (time_constant_ms <= 0) {
		filter_state_deci_deg = target_deci_deg;
	} else if (elapsed_ms > 0) {
		const float elapsed = (float)elapsed_ms;
		const float tau = (float)time_constant_ms;
		const float alpha = elapsed / (tau + elapsed);
		filter_state_deci_deg += alpha * (target_deci_deg - filter_state_deci_deg);
	}

	output.target_angle_deci_deg = (int16_t)lroundf(filter_state_deci_deg);
}

const SteeringResponse_Output* SteeringResponse_getOutput(void) {
	if (!initialized) {
		Error_Handler();
	}

	return &output;
}
