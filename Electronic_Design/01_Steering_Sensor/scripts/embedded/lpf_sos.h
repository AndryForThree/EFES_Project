#ifndef LPF_SOS_H
#define LPF_SOS_H

#include <stdbool.h>
#include <stdint.h>

#define LPF_SOS_MAX_SECTIONS 16

/* Coefficients use Q30 and scipy's denominator sign convention. */
typedef struct { int32_t b0, b1, b2, a1, a2; } lpf_sos_coeff_t;
typedef struct {
    const lpf_sos_coeff_t *sections; /* Must outlive the filter instance. */
    int32_t input_min, input_max;
    uint8_t section_count, fractional_bits;
} lpf_sos_config_t;
typedef struct { int32_t x1, x2, y1, y2; } lpf_sos_state_t;
typedef struct {
    lpf_sos_config_t config;
    lpf_sos_state_t state[LPF_SOS_MAX_SECTIONS];
    bool saturated; /* Sticky diagnostic; cleared by reset. */
} lpf_sos_t;

bool lpf_sos_init(lpf_sos_t *filter, const lpf_sos_config_t *config, int32_t initial);
void lpf_sos_reset(lpf_sos_t *filter, int32_t initial);
int32_t lpf_sos_update(lpf_sos_t *filter, int32_t input);

#endif
