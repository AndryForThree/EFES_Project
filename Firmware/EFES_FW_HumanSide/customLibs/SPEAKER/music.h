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
void music_play(music_sound_id_t sound, uint8_t requested_priority, bool loop, uint16_t loop_wait_ms);
void music_stop(void);

#endif
