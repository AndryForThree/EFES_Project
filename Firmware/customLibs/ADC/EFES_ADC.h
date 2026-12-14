// STM32G431 ADC library
// Author: Andrea Viola
// Configure the injected channels in CubeMX and initialize each ADC before reading samples

#ifndef EFES_ADC_H_
#define EFES_ADC_H_

#include "stm32g4xx_hal.h"

#include <stdbool.h>
#include <stdint.h>

// Possible positions in the Injected sampling sequence
typedef enum {
	ADC_RANK_NONE = 0,
	ADC_RANK_1 = 1,
	ADC_RANK_2,
	ADC_RANK_3,
	ADC_RANK_4
} ADC_Rank;

// Data structure used to pass samples to user
typedef struct {
	uint32_t raw;
	uint32_t voltage_mV;
	uint32_t sampled_at_ms;
	uint32_t channel;			// Channel that produced this sample, filled by the library
} ADC_Sample;

// Data structure used to identify an ADC signal
typedef struct {
	ADC_HandleTypeDef* adc;
	ADC_Rank rank;				// Position in the injected sampling sequence
	uint32_t channel;			// Expected channel, kept for reference
} ADC_Signal;

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================

void ADC_init				(ADC_HandleTypeDef* adc, ADC_Rank reference_rank);
void ADC_start				(ADC_HandleTypeDef* adc);	// Arm the ADC before starting its trigger timer

// =========================================================================
// ------------------------------ SAMPLE READ ------------------------------
// =========================================================================

bool ADC_getLatest			(ADC_Signal* signal, ADC_Sample* sample);
bool ADC_readOnce			(ADC_Signal* signal, ADC_Sample* sample);
void ADC_conversionComplete	(ADC_HandleTypeDef* adc);

#endif
