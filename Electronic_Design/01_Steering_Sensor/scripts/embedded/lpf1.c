#include "lpf1.h"
#include <limits.h>
#include <stddef.h>

static int32_t clamp_input(const lpf1_config_t *config, int32_t value)
{
    if (value < config->input_min) return config->input_min;
    if (value > config->input_max) return config->input_max;
    return value;
}

/* Shift an unsigned magnitude: no implementation-defined negative shifts.
 * Exact half-way values round away from zero. Proven bounds exclude INT64_MIN. */
static int64_t rounded_shift(int64_t value, uint8_t bits)
{
    uint64_t magnitude = (uint64_t)value;
    if (value < 0) {
    	magnitude = (uint64_t)(-value);
    }
    const uint64_t half = (UINT64_C(1) << bits) >> 1;
    const int64_t rounded = (int64_t)((magnitude + half) >> bits);
	if (value < 0) {
		return -rounded;
	}
	return rounded;
}

bool lpf1_init(lpf1_t *filter, const lpf1_config_t *config, int32_t initial_value)
{
    if (filter == NULL || config == NULL || config->fractional_bits > 30 ||
        config->b_q30 < 1 || config->b_q30 > (INT32_C(1) << 29) ||
        config->input_min >= config->input_max) return false;
    const int64_t scale = INT64_C(1) << config->fractional_bits;
    if ((int64_t)config->input_min * scale < INT32_MIN ||
        (int64_t)config->input_max * scale > INT32_MAX) return false;
    filter->config = *config;
    lpf1_reset(filter, initial_value);
    return true;
}

void lpf1_reset(lpf1_t *filter, int32_t initial_value)
{
    const int32_t value = clamp_input(&filter->config, initial_value);
    filter->previous_input = value;
    filter->output_fixed = (int32_t)((int64_t)value *
                                   (INT64_C(1) << filter->config.fractional_bits));
}

int32_t lpf1_update(lpf1_t *filter, int32_t input)
{
    input = clamp_input(&filter->config, input);
    const int64_t scale = INT64_C(1) << filter->config.fractional_bits;
    const int64_t error = ((int64_t)input + filter->previous_input) * scale
                         - INT64_C(2) * filter->output_fixed;
    /* 0 < b <= 1/2 makes the exact recurrence a convex combination of the
     * previous output and two inputs. Rounding retains the configured range.
     * |error| <= 2*(INT32_MAX-INT32_MIN), b_q30 <= 2^29:
     * the signed product and rounding addition fit safely in int64_t. */
    const int64_t increment = rounded_shift(error * filter->config.b_q30, 30);
    filter->output_fixed = (int32_t)((int64_t)filter->output_fixed + increment);
    filter->previous_input = input;
    return (int32_t)rounded_shift(filter->output_fixed, filter->config.fractional_bits);
}
