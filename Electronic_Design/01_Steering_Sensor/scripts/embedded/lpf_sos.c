#include "lpf_sos.h"
#include <limits.h>
#include <stddef.h>

static int64_t rounded_shift(int64_t value, uint8_t bits)
{
    uint64_t magnitude = (uint64_t)value;
    if (value < 0) {
    	magnitude = (uint64_t)(-value);
    }
    const int64_t rounded = (int64_t)((magnitude + ((UINT64_C(1) << bits) >> 1)) >> bits);
	if (value < 0) {
		return -rounded;
	}
	return rounded;
}

static int32_t clamp_input(const lpf_sos_config_t *config, int32_t value)
{
    if (value < config->input_min) return config->input_min;
    if (value > config->input_max) return config->input_max;
    return value;
}

static int32_t saturate(lpf_sos_t *filter, int64_t value)
{
    if (value > INT32_MAX) { filter->saturated = true; return INT32_MAX; }
    if (value < INT32_MIN) { filter->saturated = true; return INT32_MIN; }
    return (int32_t)value;
}

bool lpf_sos_init(lpf_sos_t *filter, const lpf_sos_config_t *config, int32_t initial)
{
    const int64_t q = INT64_C(1) << 30;
    if (filter == NULL || config == NULL || config->sections == NULL ||
        config->section_count == 0 || config->section_count > LPF_SOS_MAX_SECTIONS ||
        config->fractional_bits > 30 || config->input_min >= config->input_max) return false;
    const int64_t scale = INT64_C(1) << config->fractional_bits;
    if ((int64_t)config->input_min * scale < INT32_MIN ||
        (int64_t)config->input_max * scale > INT32_MAX) return false;
    for (uint8_t i = 0; i < config->section_count; ++i) {
        const lpf_sos_coeff_t c = config->sections[i];
        /* Jury stability, unity DC gain and a conservative accumulator bound. */
        if (q + c.a1 + c.a2 <= 0 || q - c.a1 + c.a2 <= 0 || q - c.a2 <= 0 ||
            (int64_t)c.b0 + c.b1 + c.b2 != q + c.a1 + c.a2) return false;
        const int32_t coefficients[5] = {c.b0, c.b1, c.b2, c.a1, c.a2};
        int64_t sum = 0;
		for (uint8_t j = 0; j < 5; ++j) {
			int64_t coefficient = coefficients[j];
			if (coefficient < 0) {
				coefficient = -coefficient;
			}
			sum += coefficient;
		}
        if (sum > (INT64_MAX - (q >> 1)) / (INT64_C(1) << 31)) return false;
    }
    filter->config = *config;
    lpf_sos_reset(filter, initial);
    return true;
}

void lpf_sos_reset(lpf_sos_t *filter, int32_t initial)
{
    const int32_t fixed = (int32_t)((int64_t)clamp_input(&filter->config, initial) *
                                  (INT64_C(1) << filter->config.fractional_bits));
    for (uint8_t i = 0; i < filter->config.section_count; ++i)
        filter->state[i] = (lpf_sos_state_t){fixed, fixed, fixed, fixed};
    filter->saturated = false;
}

int32_t lpf_sos_update(lpf_sos_t *filter, int32_t input)
{
    int32_t x = (int32_t)((int64_t)clamp_input(&filter->config, input) *
                          (INT64_C(1) << filter->config.fractional_bits));
    for (uint8_t i = 0; i < filter->config.section_count; ++i) {
        const lpf_sos_coeff_t c = filter->config.sections[i];
        lpf_sos_state_t *s = &filter->state[i];
        const int64_t acc = (int64_t)c.b0 * x + (int64_t)c.b1 * s->x1 +
                            (int64_t)c.b2 * s->x2 - (int64_t)c.a1 * s->y1 -
                            (int64_t)c.a2 * s->y2;
        const int32_t y = saturate(filter, rounded_shift(acc, 30));
        s->x2 = s->x1; s->x1 = x;
        s->y2 = s->y1; s->y1 = y;
        x = y;
    }
    return saturate(filter, rounded_shift(x, filter->config.fractional_bits));
}
