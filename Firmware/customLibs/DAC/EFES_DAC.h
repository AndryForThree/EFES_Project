// STM32G431 DAC library
// Author: Andrea Viola
// Configure the DAC channel, its trigger timer and its DMA channel in CubeMX
// Call DAC_init before setting the output or starting a stream
// The stream buffer belongs to this library, the caller writes one half at a time

#ifndef EFES_DAC_H_
#define EFES_DAC_H_

#include "stm32g4xx_hal.h"

#include <stdint.h>

#define DAC_FULL_SCALE				4095
#define DAC_DEFAULT_REFERENCE_MV	3300	// Nominal VDDA when VREF+ is not measured

// Events reported by DAC_getStreamState during a stream
typedef enum {
	DAC_STREAM_IDLE = 0,
	DAC_STREAM_FIRST_HALF,		// DMA finished the first half of the buffer
	DAC_STREAM_SECOND_HALF,		// DMA finished the second half of the buffer
	DAC_STREAM_ERROR			// DMA error or DAC under-run
} DAC_StreamEvent;

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================

// Connect the audio DAC to the trigger timer and check it generates sample_rate_hz
void DAC_init					(DAC_HandleTypeDef* dac, TIM_TypeDef* timer, uint32_t sample_rate_hz);
void DAC_setReferenceVoltage	(uint32_t reference_mV);

// =========================================================================
// ------------------------------ OUTPUT SET -------------------------------
// =========================================================================

// Write a 12-bit code, the output updates on the next trigger
void DAC_setRaw					(DAC_HandleTypeDef* dac, uint32_t raw);
void DAC_setVoltage				(DAC_HandleTypeDef* dac, uint32_t voltage_mV);

// =========================================================================
// ----------------------------- DMA STREAM --------------------------------
// =========================================================================

// Start the stream from silence and pace it with the trigger timer, which the library starts
void DAC_startStream				(TIM_TypeDef* timer);
void DAC_stopStream					(TIM_TypeDef* timer);

// Report the next DMA boundary, clear it and return which half to refill
// Return DAC_STREAM_ERROR when a DMA error or a DAC under-run is detected
DAC_StreamEvent DAC_getStreamState	(void);

// Number of samples that fit in one half of the stream buffer
uint32_t DAC_streamHalfSamples		(void);

// Store the generated samples in one half, filling the rest with silence
void DAC_streamWrite				(DAC_StreamEvent half, const uint16_t* samples, uint32_t count);

#endif
