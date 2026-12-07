#ifndef MUSIC_H
#define MUSIC_H

#include <stdbool.h>
#include <stdint.h>



// List of all available sounds that Music Lib can reproduce
typedef enum {
	MUSIC_SOUND_NAVIGATE,
	MUSIC_SOUND_SETTING_CHANGE,
	MUSIC_SOUND_CONFIRM,
	MUSIC_SOUND_DRIVE,
	MUSIC_SOUND_PARK,
	MUSIC_SOUND_ERROR,
	MUSIC_SOUND_STARTUP,
	MUSIC_SOUND_COUNT
} music_sound_id_t;

// Public API
void music_init(void);
void music_process(void);
bool music_is_playing(music_sound_id_t sound);
void music_play(music_sound_id_t sound, uint8_t requested_priority, bool loop, uint16_t loop_wait_ms);
void music_stop(void);

// Set the master gain for newly generated samples. 0 mutes, 1000 is full volume
// Values above 1000 are limited to full volume, which is the default
void music_setVolume(uint16_t gain_perMille);

#endif
