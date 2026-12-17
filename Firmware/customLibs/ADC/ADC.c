#include "EFES_ADC.h"
#include "stm32g4xx_ll_adc.h"

#include <stddef.h>

#define ADC_RANK_COUNT			4
#define ADC_READ_TIMEOUT_MS		2

_Noreturn void Error_Handler(void);

typedef struct {
	bool isInit;								// is the periph initialized?
	bool started;								// Only for background sampling: is the sampling started?
	volatile bool pending_ranks[ADC_RANK_COUNT];	// Unread ranks
	volatile uint32_t raw[ADC_RANK_COUNT];		// Latest raw value per rank
	volatile uint32_t sampled_at_ms;		// Timestamp of the last sequence
} ADC_State;

static ADC_State adc1;
static ADC_State adc2;
static uint32_t reference_index;			// ADC1 rank holding VREFINT, 0-based

static const uint32_t ranks[ADC_RANK_COUNT] = {
	ADC_INJECTED_RANK_1,
	ADC_INJECTED_RANK_2,
	ADC_INJECTED_RANK_3,
	ADC_INJECTED_RANK_4
};

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static ADC_State* get_state(const ADC_HandleTypeDef* adc) {
	if (adc->Instance == ADC1) {
		return &adc1;
	}
	return &adc2;
}

static void set_sample(ADC_Sample* sample, uint32_t raw, uint32_t reference_raw, uint32_t sampled_at_ms, uint32_t channel) {
	uint32_t reference_mV = __HAL_ADC_CALC_VREFANALOG_VOLTAGE(reference_raw, ADC_RESOLUTION_12B);
	sample->raw = raw;
	sample->voltage_mV = __HAL_ADC_CALC_DATA_TO_VOLTAGE(reference_mV, raw, ADC_RESOLUTION_12B);
	sample->sampled_at_ms = sampled_at_ms;
	sample->channel = channel;
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void ADC_init(ADC_HandleTypeDef* adc, ADC_Rank reference_rank) {
	if (	!IS_ADC_ALL_INSTANCE(adc->Instance)	) {	// Use an ADC instance supported by the G431
		Error_Handler();
	}

	ADC_State* state = get_state(adc);
	if (	LL_ADC_IsEnabled(adc->Instance)	) {	// ADC must be initialized BEFORE being enabled
		Error_Handler();
	}

	// ADC1 provides the voltage reference for both ADCs
	if (adc->Instance == ADC1) {
		reference_index = reference_rank - ADC_RANK_1;
	}

	if (HAL_ADCEx_Calibration_Start(adc, ADC_SINGLE_ENDED) != HAL_OK) {
		Error_Handler();
	}
	state->isInit = true;
}

void ADC_start(ADC_HandleTypeDef* adc) {
	if (	!IS_ADC_ALL_INSTANCE(adc->Instance)	) {	// Use an ADC instance supported by the G431
		Error_Handler();
	}

	ADC_State* state = get_state(adc);
	if (	state->started	) {	// Arm the ADC only once
		Error_Handler();
	}

	state->started = true;
	if (HAL_ADCEx_InjectedStart_IT(adc) != HAL_OK) {
		Error_Handler();
	}
}

bool ADC_getLatest(ADC_Signal* signal, ADC_Sample* sample) {
	if (	signal == NULL								||	// Provide a signal descriptor
			signal->adc == NULL							||	// Provide the ADC handle
			!IS_ADC_ALL_INSTANCE(signal->adc->Instance)	||	// Use an ADC instance supported by the G431
			sample == NULL								) {	// Provide storage for the sample
		Error_Handler();
	}

	ADC_HandleTypeDef* adc = signal->adc;
	ADC_State* state = get_state(adc);
	if (!state->started) {
		Error_Handler();
	}
	uint32_t index = signal->rank - ADC_RANK_1;

	// Copy the raw sample and its reference from the same sequence
	// For ADC2, use the latest reference measured by ADC1
	uint32_t mask = __get_PRIMASK();
	__disable_irq();
	bool has_sample = state->pending_ranks[index];
	uint32_t raw = state->raw[index];
	uint32_t reference_raw = adc1.raw[reference_index];
	uint32_t sampled_at_ms = state->sampled_at_ms;
	if (has_sample && reference_raw != 0) {
		state->pending_ranks[index] = false;
	}
	__set_PRIMASK(mask);

	if (!has_sample || reference_raw == 0) {
		return false;
	}
	set_sample(sample, raw, reference_raw, sampled_at_ms, LL_ADC_INJ_GetSequencerRanks(adc->Instance, ranks[index]));
	return true;
}

bool ADC_readOnce(ADC_Signal* signal, ADC_Sample* sample) {
	if (	signal == NULL								||	// Provide a signal descriptor
			signal->adc == NULL							||	// Provide the ADC handle
			!IS_ADC_ALL_INSTANCE(signal->adc->Instance)	||	// Use an ADC instance supported by the G431
			sample == NULL								) {	// Provide storage for the sample
		Error_Handler();
	}

	ADC_HandleTypeDef* adc = signal->adc;
	ADC_State* state = get_state(adc);
	if (!state->isInit) {
		Error_Handler();
	}
	uint32_t index = signal->rank - ADC_RANK_1;

	// Discard the first sequence because the first conversion after idle can be wrong
	for (uint32_t i = 0; i < 2; i++) {
		if (	HAL_ADCEx_InjectedStart(adc) != HAL_OK	) {	// Start a software triggered conversion
			return false;
		}
		if (	HAL_ADCEx_InjectedPollForConversion(adc, ADC_READ_TIMEOUT_MS) != HAL_OK	) {	// Wait for the sequence to finish
			HAL_ADCEx_InjectedStop(adc);
			if (adc->Instance == ADC1) {
				adc1.raw[reference_index] = 0;
			}
			return false;
		}
	}
	uint32_t raw = HAL_ADCEx_InjectedGetValue(adc, ranks[index]);
	uint32_t sampled_at_ms = HAL_GetTick();
	if (adc->Instance == ADC1) {
		// Human Side measures VREFINT by software at startup
		state->raw[reference_index] = HAL_ADCEx_InjectedGetValue(adc, ranks[reference_index]);
	}

	uint32_t reference_raw = adc1.raw[reference_index];
	if (reference_raw == 0) {
		return false;
	}
	set_sample(sample, raw, reference_raw, sampled_at_ms, LL_ADC_INJ_GetSequencerRanks(adc->Instance, ranks[index]));
	return true;
}

void ADC_conversionComplete(ADC_HandleTypeDef* adc) {
	if (	!IS_ADC_ALL_INSTANCE(adc->Instance)	) {	// Use an ADC instance supported by the G431
		Error_Handler();
	}

	ADC_State* state = get_state(adc);
	if (!state->started) {
		Error_Handler();
	}

	uint32_t rank_count = LL_ADC_INJ_GetSequencerLength(adc->Instance) + 1;
	for (uint32_t i = 0; i < rank_count; i++) {
		state->raw[i] = HAL_ADCEx_InjectedGetValue(adc, ranks[i]);
		state->pending_ranks[i] = true;
	}
	state->sampled_at_ms = HAL_GetTick();
}
