#include "EllipseFit_double.h"
#include "cordic.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846
#define RAD_TO_DEG (180.0 / PI)
#define ADC_MAX 1023
#define MAX_FIT_SAMPLES 360
#define COEFFICIENTS 4

typedef struct {
	double center_cos;
	double center_sin;
	double matrix[COEFFICIENTS];
} Correction;

typedef struct {
	int32_t center_cos;
	int32_t center_sin;
	int32_t matrix[COEFFICIENTS];
} FixedCorrection;

typedef struct {
	double center_cos;
	double center_sin;
	double amplitude_cos;
	double amplitude_sin;
	double phase_rad;
	int direction;
} Ellipse;

typedef struct {
	double phase;
	double reference;
	double angle;
	int32_t cos_adc;
	int32_t sin_adc;
} Sample;

typedef struct {
	double overall_max_deg;
	double input_max_deg;
	double correction_max_deg;
	double cordic_max_deg;
	double total_max_deg;
	double total_squared_deg;
	uint64_t samples;
	uint64_t saturated;
	uint64_t invalid;
} Result;

typedef struct {
	const char* name;
	int value;
	int min;
	int max;
} Parameter;

enum {
	ELLIPSES, FIT_SAMPLES, TEST_SAMPLES, MIN_AMPLITUDE, MAX_AMPLITUDE,
	MAX_OFFSET, MAX_PHASE_DEG, SWEEP_DEG, INPUT_BITS_MIN, INPUT_BITS_MAX,
	INPUT_BITS_STEP, CENTER_FRAC_BITS, COEFF_FRAC_BITS_MIN,
	COEFF_FRAC_BITS_MAX, COEFF_FRAC_BITS_STEP, HEADROOM_BITS,
	ITERATIONS, XY_FRAC_BITS, ANGLE_FRAC_BITS, TARGET_MDEG, PER_ELLIPSE
};

static Parameter parameters[] = {
	{"ELLIPSES",             24,   2,   1000},
	{"FIT_SAMPLES", MAX_FIT_SAMPLES, 120, MAX_FIT_SAMPLES},
	{"TEST_SAMPLES",        720,  10,  10000},
	{"MIN_AMPLITUDE",       120,  10,    500},
	{"MAX_AMPLITUDE",       380,  10,    500},
	{"MAX_OFFSET",           75,   0,    500},
	{"MAX_PHASE_DEG",        20,   0,     60},
	{"SWEEP_DEG",           170,  90,    179},
	{"INPUT_BITS_MIN",       10,   4,     24},
	{"INPUT_BITS_MAX",       14,   4,     24},
	{"INPUT_BITS_STEP",       2,   1,     20},
	{"CENTER_FRAC_BITS",     16,   0,     20},
	{"COEFF_FRAC_BITS_MIN",  12,   0,     28},
	{"COEFF_FRAC_BITS_MAX",  24,   0,     28},
	{"COEFF_FRAC_BITS_STEP",  4,   1,     28},
	{"HEADROOM_BITS",         1,   0,      3},
	{"ITERATIONS",           16,   1,     32},
	{"XY_FRAC_BITS",          4,   0,     24},
	{"ANGLE_FRAC_BITS",      16,   0,     28},
	{"TARGET_MDEG",           0,   0, 180000},
	{"PER_ELLIPSE",           0,   0,      1},
};

static int option(int index) {
	return parameters[index].value;
}

static int read_parameters(int argc, char** argv) {
	const size_t count = sizeof(parameters) / sizeof(parameters[0]);
	for (int arg = 1; arg < argc; arg++) {
		if (strcmp(argv[arg], "--help") == 0) {
			puts("Usage: sweep_steering_fit.bash [NAME=VALUE ...] > sweep.csv");
			puts("ELLIPSES includes two cases based on the ADC simulator. TARGET_MDEG=0 disables the target.");
			puts("The target is for the max numerical steering-angle error after zero subtraction.");
			puts("PER_ELLIPSE=1 reports one row per ellipse and configuration.");
			puts("HEADROOM_BITS=1 maps a unit vector to half the CORDIC input range.");
			for (size_t i = 0; i < count; i++) {
				printf("  %-22s default %5d  [%d..%d]\n", parameters[i].name,
					parameters[i].value, parameters[i].min, parameters[i].max);
			}
			return 0;
		}

		const char* equals = strchr(argv[arg], '=');
		size_t i = 0;
		if (equals != NULL) {
			size_t name_length = (size_t)(equals - argv[arg]);
			for (; i < count; i++) {
				if (strlen(parameters[i].name) == name_length &&
					strncmp(parameters[i].name, argv[arg], name_length) == 0) {
					break;
				}
			}
		} else {
			i = count;
		}
		if (i == count) {
			fprintf(stderr, "Unknown parameter: %s\n", argv[arg]);
			return -1;
		}

		char* end;
		long value = strtol(equals + 1, &end, 10);
		if (end == equals + 1 ||
			*end != '\0' ||
			value < parameters[i].min ||
			value > parameters[i].max) {
			fprintf(stderr, "%s requires an integer in [%d..%d]\n",
				parameters[i].name, parameters[i].min, parameters[i].max);
			return -1;
		}
		parameters[i].value = (int)value;
	}

	if (option(MIN_AMPLITUDE) > option(MAX_AMPLITUDE) ||
		option(MAX_OFFSET) + option(MAX_AMPLITUDE) > 511 ||
		option(INPUT_BITS_MIN) > option(INPUT_BITS_MAX) ||
		option(COEFF_FRAC_BITS_MIN) > option(COEFF_FRAC_BITS_MAX) ||
		option(HEADROOM_BITS) >= option(INPUT_BITS_MIN) - 1) {
		fputs("Invalid sweep ranges, ADC range or input headroom\n", stderr);
		return -1;
	}
	return 1;
}

// Use a fixed sequence so changing the bit widths does not change the ellipses
static double random_between(double min, double max) {
	static uint32_t state = 1;
	state = state * UINT32_C(1664525) + UINT32_C(1013904223);
	return min + (max - min) * ldexp((double)state, -32);
}

static Ellipse make_ellipse(int index) {
	if (index == 0) {
		return (Ellipse){520, 490, 250, 200, 8 / RAD_TO_DEG, 1};
	}
	if (index == 1) {
		return (Ellipse){510, 500, 210, 240, -11 / RAD_TO_DEG, -1};
	}
	const double offset = option(MAX_OFFSET);
	const double phase = option(MAX_PHASE_DEG) / RAD_TO_DEG;
	int direction = 1;
	if (index % 2 != 0) {
		direction = -1;
	}
	Ellipse ellipse = {
		.center_cos = 512 + random_between(-offset, offset),
		.center_sin = 512 + random_between(-offset, offset),
		.amplitude_cos = random_between(option(MIN_AMPLITUDE), option(MAX_AMPLITUDE)),
		.amplitude_sin = random_between(option(MIN_AMPLITUDE), option(MAX_AMPLITUDE)),
		.phase_rad = random_between(-phase, phase),
		.direction = direction
	};
	return ellipse;
}

static Sample sample_adc(const Ellipse* ellipse, double angle) {
	const double phase = ellipse->direction * angle;
	return (Sample){
		.angle = angle,
		.cos_adc = (int32_t)lround(ellipse->center_cos + ellipse->amplitude_cos * cos(phase)),
		.sin_adc = (int32_t)lround(ellipse->center_sin + ellipse->amplitude_sin * sin(phase + ellipse->phase_rad))
	};
}

static Correction make_correction(const EllipseDouble* fit) {
	const double c = cos(fit->rotationAngle);
	const double s = sin(fit->rotationAngle);
	return (Correction){
		.center_cos = fit->centerX,
		.center_sin = fit->centerY,
		.matrix = {c / fit->xAxis, s / fit->xAxis, -s / fit->yAxis, c / fit->yAxis}
	};
}

static double reference_phase(const Correction* fit, const Sample* sample) {
	const double dx = sample->cos_adc - fit->center_cos;
	const double dy = sample->sin_adc - fit->center_sin;
	return atan2(fit->matrix[2] * dx + fit->matrix[3] * dy,
		fit->matrix[0] * dx + fit->matrix[1] * dy);
}

static bool quantize(double value, int frac_bits, int32_t* result) {
	double scaled = round(ldexp(value, frac_bits));
	if (!isfinite(scaled) || scaled < INT32_MIN || scaled > INT32_MAX) {
		return false;
	}
	*result = (int32_t)scaled;
	return true;
}

static bool quantize_fit(const Correction* fit, int coeff_bits, FixedCorrection* fixed) {
	const int center_bits = option(CENTER_FRAC_BITS);
	if (!quantize(fit->center_cos, center_bits, &fixed->center_cos) ||
		!quantize(fit->center_sin, center_bits, &fixed->center_sin)) {
		return false;
	}
	for (int i = 0; i < COEFFICIENTS; i++) {
		if (!quantize(fit->matrix[i], coeff_bits, &fixed->matrix[i])) {
			return false;
		}
	}
	return true;
}

static int32_t cordic_input(int64_t value, int shift, int64_t limit, bool* saturated) {
	// Scale by a power of two and round to nearest, with ties away from zero
	if (shift > 0) {
		const int64_t half = INT64_C(1) << (shift - 1);
		if (value < 0) {
			value = -((-value + half) >> shift);
		} else {
			value = (value + half) >> shift;
		}
	} else if (shift < 0) {
		const int64_t scale = INT64_C(1) << -shift;
		if (value < -limit / scale) {
			*saturated = true;
			return (int32_t)-limit;
		}
		if (value > (limit - 1) / scale) {
			*saturated = true;
			return (int32_t)(limit - 1);
		}
		value *= scale;
	}
	if (value < -limit) {
		*saturated = true;
		value = -limit;
	}
	if (value >= limit) {
		*saturated = true;
		value = limit - 1;
	}
	return (int32_t)value;
}

static bool fixed_phases(const FixedCorrection* fit, int coeff_bits, const Sample* sample,
	const CordicConfig* config, Result* result, double* input_phase, double* cordic_phase) {
	const int64_t adc_scale = INT64_C(1) << option(CENTER_FRAC_BITS);
	const int64_t dx = sample->cos_adc * adc_scale - fit->center_cos;
	const int64_t dy = sample->sin_adc * adc_scale - fit->center_sin;
	const int64_t limit = INT64_C(1) << (config->input_bits - 1);
	const int scale_bits = (int)config->input_bits - 1 - option(HEADROOM_BITS);
	const int shift = option(CENTER_FRAC_BITS) + coeff_bits - scale_bits;
	bool saturated = false;
	const int32_t x = cordic_input(fit->matrix[0] * dx + fit->matrix[1] * dy, shift, limit, &saturated);
	const int32_t y = cordic_input(fit->matrix[2] * dx + fit->matrix[3] * dy, shift, limit, &saturated);
	if (saturated) {
		result->saturated++;
	}
	if (!cordic_goldenModel(y, x, config, cordic_phase)) {
		result->invalid++;
		return false;
	}
	*input_phase = cordic_idealModel(y, x);
	return true;
}

static double angle_error_deg(double measured, double reference) {
	return fabs(remainder(measured - reference, 2 * PI)) * RAD_TO_DEG;
}

static void evaluate(const Correction* fit, const Sample* zero, const Sample* samples,
	int direction, int coeff_bits, const CordicConfig* config, Result* result) {
	FixedCorrection fixed;
	double input_zero;
	double cordic_zero;
	if (!quantize_fit(fit, coeff_bits, &fixed)) {
		result->invalid++;
		return;
	}
	if (!fixed_phases(&fixed, coeff_bits, zero, config, result, &input_zero, &cordic_zero)) {
		return;
	}

	for (int i = 0; i < option(TEST_SAMPLES); i++) {
		const Sample* sample = &samples[i];
		double input_phase;
		double cordic_phase;
		if (!fixed_phases(&fixed, coeff_bits, sample, config, result, &input_phase, &cordic_phase)) {
			continue;
		}
		const double input_angle = direction * (input_phase - input_zero);
		const double cordic_angle = direction * (cordic_phase - cordic_zero);
		const double total_error = angle_error_deg(cordic_angle, sample->angle);

		result->input_max_deg = fmax(result->input_max_deg, angle_error_deg(input_phase, sample->phase));
		result->correction_max_deg = fmax(result->correction_max_deg, angle_error_deg(input_angle, sample->reference));
		result->cordic_max_deg = fmax(result->cordic_max_deg, angle_error_deg(cordic_angle, input_angle));
		const double numeric_error = angle_error_deg(cordic_angle, sample->reference);
		result->total_max_deg = fmax(result->total_max_deg, numeric_error);
		result->total_squared_deg += numeric_error * numeric_error;
		result->overall_max_deg = fmax(result->overall_max_deg, total_error);
		result->samples++;
	}
}

static void print_header(bool per_ellipse) {
	if (per_ellipse) {
		fputs("ellipse,center_cos,center_sin,amplitude_cos,amplitude_sin,phase_deg,direction,", stdout);
	}
	fputs("input_bits,center_frac_bits,coeff_frac_bits,headroom_bits,iterations,xy_frac_bits,angle_frac_bits,"
		"adc_fit_max_deg,input_phase_max_deg,correction_max_deg,cordic_max_deg,numeric_max_deg,numeric_rms_deg,"
		"overall_max_deg,samples,saturated_vectors,invalid", stdout);
	if (!per_ellipse) {
		fputs(",accepted_fits,rejected_fits", stdout);
	}
	puts(",target_mdeg,meets_target");
}

static bool print_result(const Result* result, int input_bits, int coeff_bits, double fit_max_deg,
	bool per_ellipse, int accepted_fits, int rejected_fits) {
	const int target_mdeg = option(TARGET_MDEG);
	double rms_deg = NAN;
	double max_deg = NAN;
	if (result->samples > 0) {
		rms_deg = sqrt(result->total_squared_deg / result->samples);
		max_deg = result->total_max_deg;
	}

	int meets_target = -1;
	if (target_mdeg > 0) {
		meets_target = result->samples > 0 && result->invalid == 0 && result->saturated == 0 &&
			max_deg <= target_mdeg / 1000.0;
	}

	printf("%d,%d,%d,%d,%d,%d,%d,%.8f,%.8f,%.8f,%.8f,%.8f,%.8f,%.8f,"
		"%" PRIu64 ",%" PRIu64 ",%" PRIu64,
		input_bits, option(CENTER_FRAC_BITS), coeff_bits, option(HEADROOM_BITS),
		option(ITERATIONS), option(XY_FRAC_BITS), option(ANGLE_FRAC_BITS),
		fit_max_deg, result->input_max_deg, result->correction_max_deg, result->cordic_max_deg,
		max_deg, rms_deg, result->overall_max_deg, result->samples, result->saturated, result->invalid);
	if (!per_ellipse) {
		printf(",%d,%d", accepted_fits, rejected_fits);
	}
	printf(",%d,%d\n", target_mdeg, meets_target);
	return meets_target == 1;
}

int main(int argc, char** argv) {
	const int parameters_ok = read_parameters(argc, argv);
	if (parameters_ok <= 0) {
		if (parameters_ok == 0) {
			return EXIT_SUCCESS;
		}
		return EXIT_FAILURE;
	}

	const int fit_count = option(FIT_SAMPLES);
	const int test_count = option(TEST_SAMPLES);
	const int min_input = option(INPUT_BITS_MIN);
	const int min_coeff = option(COEFF_FRAC_BITS_MIN);
	const int input_step = option(INPUT_BITS_STEP);
	const int coeff_step = option(COEFF_FRAC_BITS_STEP);
	const int input_count = 1 + (option(INPUT_BITS_MAX) - min_input) / input_step;
	const int coeff_count = 1 + (option(COEFF_FRAC_BITS_MAX) - min_coeff) / coeff_step;
	const double sweep_rad = option(SWEEP_DEG) / RAD_TO_DEG;
	const bool per_ellipse = option(PER_ELLIPSE) != 0;
	int32_t cos_adc[MAX_FIT_SAMPLES];
	int32_t sin_adc[MAX_FIT_SAMPLES];
	Sample* samples = malloc((size_t)test_count * sizeof(*samples));
	Result* results = calloc((size_t)input_count * coeff_count, sizeof(*results));
	if (samples == NULL || results == NULL) {
		fputs("Cannot allocate sweep buffers\n", stderr);
		free(samples);
		free(results);
		return EXIT_FAILURE;
	}

	if (per_ellipse) {
		print_header(true);
	}
	double fit_max_deg = 0.0;
	int rejected_fits = 0;
	for (int e = 0; e < option(ELLIPSES); e++) {
		const Ellipse ellipse = make_ellipse(e);
		for (int i = 0; i < fit_count; i++) {
			const double angle = -sweep_rad + 2 * sweep_rad * i / (fit_count - 1);
			const Sample sample = sample_adc(&ellipse, angle);
			cos_adc[i] = sample.cos_adc;
			sin_adc[i] = sample.sin_adc;
		}
		const EllipseDouble fit = FitEllipse_double(cos_adc, sin_adc, (int16_t)fit_count);
		if (!fit.isValid ||
			!isfinite(fit.centerX) || fit.centerX < 0 || fit.centerX > ADC_MAX ||
			!isfinite(fit.centerY) || fit.centerY < 0 || fit.centerY > ADC_MAX ||
			!isfinite(fit.rotationAngle) ||
			!isfinite(fit.xAxis) || fit.xAxis <= 0 ||
			!isfinite(fit.yAxis) || fit.yAxis <= 0) {
			rejected_fits++;
			if (per_ellipse) {
				fprintf(stderr, "Ellipse %d: fit rejected\n", e + 1);
			}
			continue;
		}

		const Correction correction = make_correction(&fit);
		const Sample zero = sample_adc(&ellipse, 0.0);
		const double reference_zero = reference_phase(&correction, &zero);
		double ellipse_fit_max_deg = 0.0;
		for (int i = 0; i < test_count; i++) {
			// Test on a separate grid with a half-sample offset
			const double angle = -sweep_rad + 2 * sweep_rad * (i + 0.5) / test_count;
			samples[i] = sample_adc(&ellipse, angle);
			samples[i].phase = reference_phase(&correction, &samples[i]);
			samples[i].reference = ellipse.direction * (samples[i].phase - reference_zero);
			ellipse_fit_max_deg = fmax(ellipse_fit_max_deg, angle_error_deg(samples[i].reference, angle));
		}

		fit_max_deg = fmax(fit_max_deg, ellipse_fit_max_deg);
		for (int i = 0; i < input_count; i++) {
			const CordicConfig config = {
				.input_bits = (unsigned)(min_input + i * input_step),
				.iterations = (unsigned)option(ITERATIONS),
				.xy_frac_bits = (unsigned)option(XY_FRAC_BITS),
				.angle_frac_bits = (unsigned)option(ANGLE_FRAC_BITS),
			};
			for (int j = 0; j < coeff_count; j++) {
				const int coeff_bits = min_coeff + j * coeff_step;
				if (per_ellipse) {
					Result result = {0};
					evaluate(&correction, &zero, samples, ellipse.direction, coeff_bits, &config, &result);
					printf("%d,%.4f,%.4f,%.4f,%.4f,%.4f,%d,", e + 1, ellipse.center_cos, ellipse.center_sin,
						ellipse.amplitude_cos, ellipse.amplitude_sin, ellipse.phase_rad * RAD_TO_DEG, ellipse.direction);
					print_result(&result, (int)config.input_bits, coeff_bits, ellipse_fit_max_deg, true, 0, 0);
				} else {
					evaluate(&correction, &zero, samples, ellipse.direction, coeff_bits, &config,
						&results[i * coeff_count + j]);
				}
			}
		}
	}

	const int accepted_fits = option(ELLIPSES) - rejected_fits;
	if (accepted_fits == 0) {
		fputs("All ellipse fits were rejected\n", stderr);
		free(samples);
		free(results);
		return EXIT_FAILURE;
	}
	fprintf(stderr, "%d ellipses fitted, %d rejected. ADC + double fit max error: %.6f deg\n",
		accepted_fits, rejected_fits, fit_max_deg);
	if (!per_ellipse) {
		print_header(false);
		bool found_target = false;
		for (int i = 0; i < input_count; i++) {
			for (int j = 0; j < coeff_count; j++) {
				const int input_bits = min_input + i * input_step;
				const int coeff_bits = min_coeff + j * coeff_step;
				bool meets_target = print_result(&results[i * coeff_count + j], input_bits, coeff_bits,
					fit_max_deg, false, accepted_fits, rejected_fits);
				if (meets_target && !found_target) {
					fprintf(stderr, "First configuration meeting target: %d input bits, %d coefficient fractional bits\n",
						input_bits, coeff_bits);
					found_target = true;
				}
			}
		}
		if (option(TARGET_MDEG) > 0 && !found_target) {
			fputs("No configuration met the numeric error target\n", stderr);
		}
	}

	free(samples);
	free(results);
	return EXIT_SUCCESS;
}
