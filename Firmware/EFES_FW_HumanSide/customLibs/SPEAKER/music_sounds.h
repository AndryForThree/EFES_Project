#ifndef MUSIC_SOUNDS_H
#define MUSIC_SOUNDS_H

#include <stddef.h>
#include "music.h"
#include "flash_assets_generated.h"

// ===========================================================================
// ------------------ Synthesizable sound data structures --------------------
// For the music library, a synthesizable sound (basically a sound that the
// library will generate at run-time from sinusoidal components at different 
// frequencies), is a series of notes generated in succession 
// Each note is the composition (just the sum) of different tones that play 
// for a specific amount of time (duration)
// Each tone is a sine at difefernt ferquency, with a specific attack and 
// relase time, and a specific gain
// ===========================================================================

#define MUSIC_TONES_PER_NOTE 2

typedef struct {
	uint16_t frequency_hz;
	uint16_t gain_permille;
	uint8_t attack_ms;
	uint8_t release_ms;
} tone_t;

typedef struct {
	uint16_t duration_ms;
	tone_t tones[MUSIC_TONES_PER_NOTE]; // Frequency zero leaves a slot silent
} note_t;

typedef struct {
	const note_t *notes;
	size_t count;
} music_sound_t;


// ===========================================================================
// ----------------------- Stereo Mono sounds (PCM) --------------------------
// 
// ===========================================================================

typedef struct {
	FlashAssetId asset_id;
	uint32_t sample_count;
	uint32_t sample_rate_hz;
} music_mono_t;

#define MUSIC_SYNTH_COUNT	MUSIC_SOUND_STARTUP
#define MUSIC_PCM_COUNT		(MUSIC_SOUND_COUNT - MUSIC_SYNTH_COUNT)

extern const music_sound_t music_sounds[MUSIC_SYNTH_COUNT];
extern const music_mono_t music_mono_sounds[MUSIC_PCM_COUNT];

#endif
