// This library drives the speaker with sounds synthesized on the MCU
// or with prerecorded mono PCM audio read from external flash
// A timer paces the DAC while DMA transfers samples from a double buffer
// The DAC converts the samples into an analog signal for the speaker amplifier

#include "music.h"
#include "music_sounds.h"
#include "FlashAssetManager.h"
#include "main.h"
#include "stm32g4xx_ll_dac.h"
#include "stm32g4xx_ll_dma.h"
#include "stm32g4xx_ll_tim.h"

#include <stdbool.h>
#include <stdint.h>

// Match the timer, DAC and DAC channel configured in CubeMX. Use an APB1 timer
#define MUSIC_TIMER				TIM2
#define MUSIC_DAC				DAC1
#define MUSIC_DAC_CHANNEL		LL_DAC_CHANNEL_1
#define MUSIC_DAC_UNDERRUN_FLAG	LL_DAC_FLAG_DMAUDR1	// Flag for DAC under*rn on DMA (DAC is triggered but no DMA data available)
#define MUSIC_DMA				DMA1
#define MUSIC_DMA_CHANNEL		LL_DMA_CHANNEL_2

// Define the Flags for the chosen DMA
// Each DMA channel occupies four bits in ISR and IFCR (registers of the DMA peripheral)
#define DMA_FLAG_SHIFT			(4 * MUSIC_DMA_CHANNEL)
#define DMA_HALF_FLAG			(DMA_ISR_HTIF1 << DMA_FLAG_SHIFT)	// Half the buffer has been transferred
#define DMA_COMPLETE_FLAG		(DMA_ISR_TCIF1 << DMA_FLAG_SHIFT)	// The entire buffer has been transferred
#define DMA_ERROR_FLAG			(DMA_ISR_TEIF1 << DMA_FLAG_SHIFT)	// DMA channel has an error
#define DMA_CLEAR_ALL_FLAGS		(DMA_IFCR_CGIF1 << DMA_FLAG_SHIFT)	// Flag to clear all DMA flags of the chosen channel

#define BLOCK_SAMPLES		512		// 
#define DAC_VREF_MV			3300
#define DAC_MAX_SWING_MV_PP	500		// PAM8301 input limit for the 1 W speaker
#define DAC_CODE_COUNT		4096
#define DAC_MIDPOINT		(DAC_CODE_COUNT / 2)
// Round the peak code down so the nominal swing stays within the limit
#define DAC_PEAK_CODE_OFFSET	(DAC_MAX_SWING_MV_PP * DAC_CODE_COUNT / (2 * DAC_VREF_MV))

#define SINE_SAMPLES 		64		// 
#define PCM16_SCALE			32768
#define GAIN_PERMILLE_SCALE	1000
#define FULL_TURN_MRAD 		6283 	// Number of milliradians to complete one sine period (2 * pi)
#define ENVELOPE_MAX 		1024	// 
#define ENVELOPE_SCALE 		(ENVELOPE_MAX * ENVELOPE_MAX)		// 


static const int16_t sine_table_PCM16 [SINE_SAMPLES] = {
	0,			3212,		6393,		9512,		12539,		15446,		18204,		20787,
	23170,		25329,		27245,		28898,		30273,		31356,		32137,		32609,
	32767,		32609,		32137,		31356,		30273,		28898,		27245,		25329,
	23170,		20787,		18204,		15446,		12539,		9512,		6393,		3212,
	0,			-3212,		-6393,		-9512,		-12539,	-15446,	-18204,	-20787,
	-23170,	-25329,	-27245,	-28898,	-30273,	-31356,	-32137,	-32609,
	-32767,	-32609,	-32137,	-31356,	-30273,	-28898,	-27245,	-25329,
	-23170,	-20787,	-18204,	-15446,	-12539,	-9512,		-6393,		-3212
};


// Struct that contains all the informations about a tone that i being played
// These data are saved in a struct in order to reduce re-calulations at each 
// Timer tick, improving the overall performace of the library 
typedef struct {
	uint32_t phase_mrad;	// Current phase (in milli-radiants) of the sinusoidal wave of the Tone
	uint32_t step_mrad;		// Phase steps (in milli-radiants) to be added at each Timer Tick of sinusoidal wave of the Tone
	uint32_t attack_ticks;	// Number of Timer Ticks to perform the Attack
	uint32_t release_ticks;	// Number of Timer Ticks to perform the Relase
} tone_sine_state_t;



// Status of the Music library

// General status
static bool				isSoundActive;				// Is some sound being played?
static music_sound_id_t current_sound;				// ID of the current sound
static uint8_t			priority;					// Priority of the current sound
static bool				loop_active;				// Is the current sound a loop?
static uint32_t 		loop_delay_ticks;			// Number of timer ticks between loop sound generations
static uint32_t 		loop_delay_current_ticks;	// Number of ticks elapsed in the current loop dalay
static uint32_t 		audio_ticks_left;			// Number of samples left to complete the current note (for syntesized) or trace (for mono)
static uint16_t			volume_gain_permille = GAIN_PERMILLE_SCALE;

// Status for Synthesized Sounds
static size_t				current_note_index;		// Index of the currently played note (if sound is synthesized)
static uint32_t 			note_elapsed_ticks;		// Samples generated for the current note
static tone_sine_state_t 	tone_sine_state[MUSIC_TONES_PER_NOTE];	// State of all the Tones in the current note!

// Status for Mono Sounds
static uint32_t sample_rate_hz;
static uint32_t mono_offset;				// Byte offset of the next PCM samples
// Keep Flash DMA away from the DAC buffers when playback is interrupted
static uint16_t pcm_samples[BLOCK_SAMPLES];
static bool pcm_read_pending;
static bool pcm_ready;
static bool discard_pcm_read;

// DMA Status
static uint16_t dma_samples[2][BLOCK_SAMPLES];	// 2 Alternating Buffers where the Samples to be played are stored
static uint16_t block_length[2];				// How many valid samples thare are in each one of the 2 Alternating Buffers?
static uint16_t block_samples_written;
static uint8_t blocks_prefilled;

typedef enum {
	AUDIO_FILL_PENDING,
	AUDIO_FILL_READY,
	AUDIO_FILL_FAILED
} audio_fill_result_t;

// =========================================================================
// ---------------------------- PRIVATE HELPER -----------------------------
// =========================================================================

// Transform millisecond value into a Timer numer of Ticks
static uint32_t millisecondsToTicks(uint32_t milliseconds) {
	return (uint32_t)(((uint64_t)milliseconds * sample_rate_hz + 500) / 1000);
}

// Apply the master volume before mapping PCM to the allowed DAC swing
static uint16_t pcm16ToDac12(int16_t sample) {
	int32_t volume_sample = (int32_t)sample * volume_gain_permille / GAIN_PERMILLE_SCALE;
	int32_t scaled_sample = volume_sample * DAC_PEAK_CODE_OFFSET;

	// Round to the nearest DAC code symmetrically around midscale
	if (scaled_sample < 0) {
		scaled_sample -= PCM16_SCALE / 2;
	} else {
		scaled_sample += PCM16_SCALE / 2;
	}

	return (uint16_t)(DAC_MIDPOINT + scaled_sample / PCM16_SCALE);
}

// Check if the sound ID is a Mono sound or Synthesized sound
static bool isSoundMono(music_sound_id_t sound) {
	return sound >= MUSIC_SYNTH_COUNT;
}

// Return the sine table value closest to the given phase (round to the nearest to reduce
// distortions)
static int32_t sine(uint32_t phase_mrad) {
	uint32_t index = (phase_mrad * SINE_SAMPLES + FULL_TURN_MRAD / 2) / FULL_TURN_MRAD;
	return sine_table_PCM16[index & (SINE_SAMPLES - 1)];
}

// Return a [0; ENVELOPE_MAX] gain for the sineusoidal waves during the Attack and Relase phases
// (basically to get a smoother attack and relase phases)
// The ramp is sin^2, in order to smooth out the start and finish of it (the values for 
// sin are taken from the first quarter of sin table, the zone where the sine is growing
// from 0 to its maximum value) 
static uint32_t envelopeRamp(uint32_t elapsed_ticks, uint32_t ramp_ticks) {
	// If the envelope is completed, the envelope multiplier is the maximum (no 
	// attenuation due to the envelope)
	if (elapsed_ticks >= ramp_ticks) {
		return ENVELOPE_MAX;
	}

	// Map the ramp progress to the first quarter of the sine table and round to the nearest index
	uint32_t index = (elapsed_ticks * (SINE_SAMPLES / 4) + ramp_ticks / 2) / ramp_ticks;
	
	// retrive the sin value from the sin table
	uint32_t value = (uint32_t)sine_table_PCM16[index];

	// Compute the divisor that scales the squared sine to 0..ENVELOPE_MAX
	uint32_t scale = PCM16_SCALE * PCM16_SCALE / ENVELOPE_MAX;

	// return the sin^2 value, scaled to fit in the [0; ENVELOPE_MAX] scale
	// and rounded to the nearest integer
	return (value * value + scale / 2) / scale;
}

// Setup the Music library states in order to change the note
static void startNoteTones(const note_t *note, uint32_t duration_ticks) {
	uint32_t total_gain_permille = 0;

	// Setup EACH tone that can be present in the note
	for (size_t i = 0; i < MUSIC_TONES_PER_NOTE; i++) {
		// get the current tone
		const tone_t *tone 		= &note->tones[i];
		if (tone->frequency_hz != 0) {
			total_gain_permille += tone->gain_permille;
		}
		
		// Check if the tone parameters are realistic and compatible with the sound synthesization
		// capabilities of the library
		if (	(tone->attack_ms > note->duration_ms) 		||	
				(tone->release_ms > note->duration_ms)		||
				(2 * tone->frequency_hz >= sample_rate_hz)	||
				(tone->gain_permille > GAIN_PERMILLE_SCALE)	||
				(total_gain_permille > GAIN_PERMILLE_SCALE)) {
			Error_Handler();
		}
		
		// Set up the state of the tone	
		tone_sine_state[i].phase_mrad = 0;	// Start with 0 phase (basically generated sinusoidal always start from 0)
		
		// Compute how much milli-radiant of phase must be added to the tone's sine at each tick
		// The formula is:  Phase advance per tick = milliradians per turn * tone frequency / sample rate
		// The formula above is rounded to the nearest integer
		tone_sine_state[i].step_mrad 		= (tone->frequency_hz * FULL_TURN_MRAD + sample_rate_hz / 2) / sample_rate_hz;
		
		// Define how many ticks are needed to complete the Attack phase
		uint32_t attack_ticks				= millisecondsToTicks(tone->attack_ms);	// Number of ticks to complete Attack
		tone_sine_state[i].attack_ticks 	= attack_ticks;
		
		// Define how many ticks are needed to complete the Relase phase
		uint32_t release_ticks				= millisecondsToTicks(tone->release_ms);	// Number of ticks to complete Relase
		tone_sine_state[i].release_ticks	= release_ticks;
	}
}

// Generate the next signed 16-bit PCM sample for the synthesized sound
static int16_t nextSample(void) {
	// Retrive the current sound static structure
	const music_sound_t *sound = &music_sounds[current_sound];	
	if (current_note_index >= sound->count) {
		Error_Handler();
		return 0;
	}

	// retrive the current note that must be played
	const note_t *note = &sound->notes[current_note_index];
	uint32_t duration_ticks = millisecondsToTicks(note->duration_ms);
	
	// If the note already finished, this is a misuse of the next sample function
	// so generate Fatal Error
	if (note_elapsed_ticks >= duration_ticks) {
		Error_Handler();
		return 0;
	}

	// Start up the tones state for the current note
	if (note_elapsed_ticks == 0) {
		startNoteTones(note, duration_ticks);
	}


	uint32_t	elapsed_ticks	= note_elapsed_ticks++;
	uint32_t	remaining_ticks	= duration_ticks - 1 - elapsed_ticks;
	int32_t		note_sample 	= 0;	// Note sample, which is the sum of samples coming from the various tones
	for (size_t i = 0; i < MUSIC_TONES_PER_NOTE; i++) {
		tone_sine_state_t *tone_state = &tone_sine_state[i];
		if (tone_state->step_mrad == 0) {
			continue;
		}

		// Define the gain to be applied to the sine wave (formed by Attack and relase gains, and by the 
		// general gain of the tone)
		uint32_t attack_gain			= envelopeRamp(elapsed_ticks, tone_state->attack_ticks);
		uint32_t release_gain			= envelopeRamp(remaining_ticks, tone_state->release_ticks);
		uint32_t gain_permille			= note->tones[i].gain_permille;
		uint32_t total_gain_permille	= (gain_permille * attack_gain * release_gain + ENVELOPE_SCALE / 2) / ENVELOPE_SCALE;
		
		// Define the sine sample closest to the current phase value of the tone
		int32_t sine_base_sample = sine(tone_state->phase_mrad);
		
		// Define the actual scaled sample
		note_sample += (int32_t)total_gain_permille * sine_base_sample;
		
		// update the phase of the tone with the pre-computed phase step
		tone_state->phase_mrad += tone_state->step_mrad;
		if (tone_state->phase_mrad >= FULL_TURN_MRAD) {
			// Keep the tone phase in the [0; 2*pi] range
			tone_state->phase_mrad -= FULL_TURN_MRAD;
		}
	}

	// Update the current note, if the current note finished
	if (note_elapsed_ticks == duration_ticks) {
		current_note_index++;
		note_elapsed_ticks = 0;
	}

	// Remove the per-mille gain scale to get a signed PCM16 sample
	return (int16_t)(note_sample / GAIN_PERMILLE_SCALE);
}

static void rewindSound(void) {
	loop_delay_current_ticks = 0;
	if (isSoundMono(current_sound)) {
		const music_mono_t *mono = &music_mono_sounds[current_sound - MUSIC_SYNTH_COUNT];
		mono_offset = 0;
		audio_ticks_left = mono->sample_count;
	} else {
		const music_sound_t *sound = &music_sounds[current_sound];
		current_note_index = 0;
		note_elapsed_ticks = 0;
		audio_ticks_left = 0;
		for (size_t i = 0; i < sound->count; i++) {
			audio_ticks_left += millisecondsToTicks(sound->notes[i].duration_ms);
		}
	}
}

static void fillSilence(uint16_t *output, uint16_t count) {
	if (count == 0) {
		Error_Handler();
		return;
	}

	for (uint16_t i = 0; i < count; i++) {
		output[i] = DAC_MIDPOINT;
	}
}



static audio_fill_result_t fillAudio(uint16_t* output, uint16_t count) {
	if (count == 0) {
		Error_Handler();
	}

	// if the sound is Mono, retrive the samples from flash
	if (isSoundMono(current_sound)) {
		// Count how many bytes should be read from flash
		uint16_t byte_count = count * sizeof(*output);

		// Read from flash, and put the result in the buffer
		if (!pcm_read_pending) {
			const music_mono_t* mono = &music_mono_sounds[current_sound - MUSIC_SYNTH_COUNT];
			pcm_read_pending = FlashAssetManager_read(mono->asset_id, mono_offset, pcm_samples, byte_count, &pcm_ready);
			return AUDIO_FILL_PENDING;
		}
		if (discard_pcm_read) {
			return AUDIO_FILL_PENDING;
		}

		if (!pcm_ready) {
			return AUDIO_FILL_PENDING;
		}
		pcm_read_pending = false;

		// Advance the flash address with how many bytes were read
		mono_offset += byte_count;
		for (uint16_t i = 0; i < count; i++) {
			output[i] = pcm16ToDac12((int16_t)pcm_samples[i]);
		}
		pcm_ready = false;
	} else {
		// If the audio is synthesizable, generate how many samples as required
		for (uint16_t i = 0; i < count; i++) {
			output[i] = pcm16ToDac12(nextSample());
		}
	}
	return AUDIO_FILL_READY;
}

// Prepare one buffer for DMA usage
static audio_fill_result_t fillBlock(uint16_t* output, uint16_t* length) {
	
	// Fill the block with active samples (active sound sample, or loop pause silence)
	uint16_t	samples_written	= block_samples_written;
	bool		sample_ended	= false;
	while (samples_written < BLOCK_SAMPLES && !sample_ended) {
		uint16_t space = BLOCK_SAMPLES - samples_written;
		
		// Check if some active samples must be added to the Block (there is at least 1 
		// active sample to be prepared in the current sound)
		if (audio_ticks_left != 0) {
			
			// Define ho many active samples can be added to the current block
			uint16_t count;
			if (audio_ticks_left < space) {
				// If active samples are less than Block samples, only add to the block how many active samples I have available 
				count = audio_ticks_left;	 
			} else {
				// If active samples are more than Block samples, fill the block with active samples
				count = space;				
			}

			// Fill the block with how many samples I defined earlier
			audio_fill_result_t result = fillAudio(output + samples_written, count);
			if (result != AUDIO_FILL_READY) {
				// If the fill failed, it means that Audio trace could not be retrived
				// --> runtime error, just report the fail	
				block_samples_written = samples_written;
				return result;
			}

			// Update the counters with the samples added to the block
			audio_ticks_left	-= count;
			samples_written		+= count;

		// Write the pause/sillence between two looped sounds 
		} else if (loop_active && (loop_delay_current_ticks < loop_delay_ticks)) {

			// Define how many Silence samples can be added to the Block
			uint32_t count;
			uint32_t remaining_ticks = loop_delay_ticks - loop_delay_current_ticks;
			if (remaining_ticks < space) {
				count = remaining_ticks;
			} else {
				count = space;
			}

			// Fill the block with how many Silence samples as defined above
			fillSilence(output + samples_written, count);

			// Update the counters with the samples added to the block
			loop_delay_current_ticks	+= count;
			samples_written				+= count;
		
		// If no active sample was added nor silence sample was added, check what is
		// the situation
		} else {
			// If no sample was added, and there is no loop, the sound is finished!
			if (!loop_active) {
				sample_ended = true;

			// Loop is active and no sample was added, start the sound from scratch,
			// so I can add again new samples
			} else {
				rewindSound();
			}
		}
	}

	// Define the block length as the numer of active samples I wrote in it
	*length = samples_written;

	// Fill the rest of the block with Silence, so DMA can coninua working without need
	// to stop it when active samples ends
	if (samples_written < BLOCK_SAMPLES) {
		fillSilence(output + samples_written, BLOCK_SAMPLES - samples_written);
	}
	
	block_samples_written = 0;
	return AUDIO_FILL_READY;
}

static void stopStream(void) {
	// Stop the Music Timer from counting ticks
	LL_TIM_DisableCounter				(MUSIC_TIMER);
	
	// Disable the DMA transfers
	LL_DAC_DisableDMAReq				(MUSIC_DAC, MUSIC_DAC_CHANNEL);	// Stop the DAC requests if DMA inputs
	LL_DMA_DisableChannel				(MUSIC_DMA, MUSIC_DMA_CHANNEL);		// Stop the DMA itself
	MUSIC_DMA->IFCR	= DMA_CLEAR_ALL_FLAGS;													// Clear all pendig flags in the DMA
	WRITE_REG(MUSIC_DAC->SR, MUSIC_DAC_UNDERRUN_FLAG);										// Clear the under-run flag of the DAC
	
	// Set the DAC output to the midpoint (basically the 0 for the generated sinusoidal waves)
	LL_DAC_DisableTrigger				(MUSIC_DAC, MUSIC_DAC_CHANNEL);		// Disable input trigger for DAC (necessary because I need 
																								// the input I give to DAC to be applied immediately, without any trigger event)
	LL_DAC_ConvertData12RightAligned	(MUSIC_DAC, MUSIC_DAC_CHANNEL, DAC_MIDPOINT);	// Set the DAC to the midpoint
}


static void startStream(void) {
	// Reset the timer counter, so it starts from 0 when started
	LL_TIM_SetCounter		(MUSIC_TIMER, 0);

	// Set the DMA transfer length to cover both alternating buffer sizes
	LL_DMA_SetDataLength	(MUSIC_DMA, MUSIC_DMA_CHANNEL, 2 * BLOCK_SAMPLES);

	// Enable the DMA channel, DAC DMA requests and DAC triggering from Timer
	LL_DMA_EnableChannel	(MUSIC_DMA, MUSIC_DMA_CHANNEL);
	LL_DAC_EnableDMAReq		(MUSIC_DAC, MUSIC_DAC_CHANNEL);
	LL_DAC_EnableTrigger	(MUSIC_DAC, MUSIC_DAC_CHANNEL);

	// Wake the amplifier
	HAL_GPIO_WritePin	(SPEAKER_nShutdown_GPIO_Port, SPEAKER_nShutdown_Pin, GPIO_PIN_SET);

	// Start the main Tick timer
	LL_TIM_EnableCounter(MUSIC_TIMER);
}

static void resetFill(void) {
	discard_pcm_read = pcm_read_pending;
	block_samples_written = 0;
	blocks_prefilled = 0;
}

static void prefillStream(void) {
	// Fill both DMA halves before starting the sample stream
	// If only 1 Block is needed, the second one will have block_legth[1] = 0, and so the
	// music_process will be able to recognise that and stop the stream
	while (blocks_prefilled < 2) {
		audio_fill_result_t result = fillBlock(dma_samples[blocks_prefilled],
											   &block_length[blocks_prefilled]);
		if (result == AUDIO_FILL_PENDING) {
			return;
		}
		if (result == AUDIO_FILL_FAILED) {
			music_stop();
			return;
		}
		blocks_prefilled++;
	}

	// Start the DMA stream to DAC
	startStream();
}


// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void music_setVolume(uint16_t gain_perMille) {
	if (gain_perMille > GAIN_PERMILLE_SCALE) {
		gain_perMille = GAIN_PERMILLE_SCALE;
	}

	volume_gain_permille = gain_perMille;
}

void music_init(void) {
	// Define the input clock for the timer (APB1)
	uint32_t timer_clock_hz = HAL_RCC_GetPCLK1Freq();

	// If there is a prescaler on the APB1 clock source (PPRE1 field in CRFG register of RCC), 
	// the timer gets double the frequency (see datasheet)
	if ((RCC->CFGR & RCC_CFGR_PPRE1_2) != 0) {
		timer_clock_hz *= 2;
	}

	// initialize the state of the library as No Sound is produced
	music_stop();

	// Define the divider that the timer imposes on its input clock to generate the DAC triggers
	uint64_t timer_divider = ((uint64_t)LL_TIM_GetPrescaler(MUSIC_TIMER) + 1) *
		((uint64_t)LL_TIM_GetAutoReload(MUSIC_TIMER) + 1);
	
	// Sample rate is the trigger frequency (clock frequency at input of the timer, divided by 
	// the frequency divider imposed by the timer itself)
	sample_rate_hz = (uint32_t)((timer_clock_hz + timer_divider / 2) / timer_divider);
	if (sample_rate_hz == 0) {
		Error_Handler();
	}
 	
	// Enable the DAC analog output generation (because no sound is produced, its digital input sets
	// it at half range, basically the 0 value of the sinusodal value that it can generate!)
	LL_DAC_Enable(MUSIC_DAC, MUSIC_DAC_CHANNEL);

	// Configure the DMA that will be used to pass data to the DAC 
	LL_DMA_ConfigAddresses(
		MUSIC_DMA, 								// DMA peripheral used
		MUSIC_DMA_CHANNEL, 					// DMA channel used
		(uint32_t)(uintptr_t)dma_samples,	// Pointer to the DMA buffer
		LL_DAC_DMA_GetRegAddr(MUSIC_DAC, MUSIC_DAC_CHANNEL, LL_DAC_DMA_REG_DATA_12BITS_RIGHT_ALIGNED),	// Define the target where DMA will write the data from memory
		LL_DMA_DIRECTION_MEMORY_TO_PERIPH);	// Define the DMA Direction. RAM is the source of Data, DAC is the target!
}


bool music_is_playing(music_sound_id_t sound) {
	return isSoundActive && current_sound == sound;
}

void music_process(void) {
	if (discard_pcm_read && pcm_ready) {
		pcm_ready = false;
		pcm_read_pending = false;
		discard_pcm_read = false;
	}

	// If there is no sound to be generated, just do nothing
	if (!isSoundActive) {
		return;
	}
	if (blocks_prefilled < 2) {
		prefillStream();
		return;
	}

	// If there is sound being generated, check if the DMA needs care
	// (if the current DMA block finished transmission, prepare the next block on the block that 
	// just finished)
	uint32_t flags = MUSIC_DMA->ISR;									// Retrive the DMA flags, to check the DMA status
	uint32_t boundaries = flags & (DMA_HALF_FLAG | DMA_COMPLETE_FLAG);	// Check if at least one block completed
	
	// Check for erroneous situations, and in that case just stop the music (so the state of the music
	// library is resetted)
	if (	((flags & DMA_ERROR_FLAG) != 0)					|| 		// CHeck for error on DMA 
			(MUSIC_DAC->SR & MUSIC_DAC_UNDERRUN_FLAG) != 0	||		// CHeck for under-run on DAC (DAC asked a value, but DMA was not ready)
			(boundaries == (DMA_HALF_FLAG | DMA_COMPLETE_FLAG))) {	// DMA completed both the half and full send. (not possible, it means that the block wasn't updated properly)
		music_stop();
		return;
	}
	
	// If the DMA does not reach any boundary, no block finished and so no update is needed
	if (boundaries == 0) {
		return;
	}

	// Identify the completed DMA half and the boundary that will follow
	uint8_t finished;
	if ((boundaries & DMA_HALF_FLAG) != 0) {
		finished = 0;
	} else {
		finished = 1;
	}

	// If the block that is playing now (the block that did NOT finish) has no valid sample 
	// in it, sound generation must be ended
	if (block_length[!finished] == 0) {
		music_stop();
		return;
	}

	// Refill the half buffer that the DMA has just finished reading
	// Stop playback if the next block could not be prepared because of a run time error
	audio_fill_result_t result = fillBlock(dma_samples[finished], &block_length[finished]);
	if (result == AUDIO_FILL_PENDING) {
		return;
	}
	if (result == AUDIO_FILL_FAILED) {
		music_stop();
		return;
	}
	
	// Reset the flags that were risen on the DMA (flags are resetted by writing 1 in reg IFCR 
	// in the same position as they were risen in ISR)
	MUSIC_DMA->IFCR = boundaries;
}


void music_play(music_sound_id_t sound, uint8_t requested_priority, bool loop, uint16_t loop_wait_ms) {
	// Check if the requested sound is a valid sound in the available sound library
	if ((unsigned int)sound >= MUSIC_SOUND_COUNT) {
		Error_Handler();
	}

	// Check if the Mono sound has all its parameters valid
	if (isSoundMono(sound)) {
		const music_mono_t *mono = &music_mono_sounds[sound - MUSIC_SYNTH_COUNT];
		if ((mono->sample_rate_hz != sample_rate_hz)	||	// Sample rate of the Mono Track must be the same as the DAC update (so it will be reproduced at the expeded speed)		
			(mono->sample_count == 0)) {	// Does the Mono track have at least one valid sample?
			Error_Handler();
		}
	} else {
		const music_sound_t *synth = &music_sounds[sound];
		if (synth->notes == NULL || synth->count == 0) {
			Error_Handler();
			return;
		}
	}

	// Update the current music state, before trying to request a new sound
	// Can be useful if the the previous sound finished, and so the new sound will ALWAYS be accepted
	music_process();

	// Only a higher priority can interrupt an active sound
	if (isSoundActive && (requested_priority <= priority)) {
		return;
	}

	// Stop the previous stream before changing the state of the music library
	stopStream();
	resetFill();

	// Set up the state of the Music Library in order to accept the new sound
	priority					= requested_priority;
	current_sound				= sound;
	loop_active					= loop;
	loop_delay_ticks			= millisecondsToTicks(loop_wait_ms);	// Compute how many Ticks to wait between two looped sound generations
	rewindSound();		// Set the current sound state to a completely new one (so I can start playing it from the start)
	if (audio_ticks_left == 0) {
		Error_Handler();
		return;
	}
	isSoundActive = true;
	

	prefillStream();
}

void music_stop(void) {
	// Shutodown the D-class Amplifier in order to reduce the power consumption when no sound is generated
	HAL_GPIO_WritePin(SPEAKER_nShutdown_GPIO_Port, SPEAKER_nShutdown_Pin, GPIO_PIN_RESET);
	
	// Stop DMA sample transfers to DAC and return the DAC output to midscale (because it is
	// no more controlled by DMA inputs)
	stopStream();

	// Set the Music Library state so that no sound is played
	isSoundActive = false;
	loop_active = false;
	resetFill();
}
