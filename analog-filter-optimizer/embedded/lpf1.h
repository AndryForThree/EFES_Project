#ifndef LPF1_H
#define LPF1_H

#include <stdbool.h>
#include <stdint.h>

/* Coefficients come from fixed_filter.py. All API values use input units.
 * One state per channel; calls must follow the configured sampling rate. */
typedef struct {
    int32_t b_q30;
    int32_t input_min;
    int32_t input_max;
    uint8_t fractional_bits;
} lpf1_config_t;

typedef struct {
    lpf1_config_t config;
    int32_t previous_input;
    int32_t output_fixed;
} lpf1_t;

bool lpf1_init(lpf1_t *filter, const lpf1_config_t *config, int32_t initial_value);
void lpf1_reset(lpf1_t *filter, int32_t initial_value);
/* Out-of-range inputs are clamped; configuration must have passed init. */
int32_t lpf1_update(lpf1_t *filter, int32_t input);

#endif
