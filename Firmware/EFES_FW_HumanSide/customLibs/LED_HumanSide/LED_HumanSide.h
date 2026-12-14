// Human Side LED application layer
// Author: Andrea Viola
// ------------------------------------------------------------------------------------
// Gives meaning to the bits of the LED chain: the 8 LED speed strip and the 8
// status LEDs. The App configures each element once, and process advances the
// animations. Elements are independent, so the strip and every single status
// LED can run different animations at the same time.
//
// Times are in milliseconds. Reapplying the same configuration keeps the
// current phase, so calling the setters every loop is harmless.
//
// The startup animation is a scene: while it runs it ignores the configuration
// and drives the whole chain and the brightness. When it ends the previous
// configuration takes effect again.
// ====================================================================================

#ifndef LED_HUMAN_SIDE_H
#define LED_HUMAN_SIDE_H

#include <stdbool.h>
#include <stdint.h>

// Animations available on the speed strip
typedef enum {
	LED_HUMAN_STRIP_OFF,
	LED_HUMAN_STRIP_FILL,	// Lights the strip from the first LED; percent is the fill percentage
	LED_HUMAN_STRIP_WAVE,	// Opens from the center and closes back
	LED_HUMAN_STRIP_F1,		// Alternating patterns, like F1 start lights
	LED_HUMAN_STRIP_FAULT,	// Outer LEDs fixed, to be read at a glance
	LED_HUMAN_STRIP_COUNT
} LED_HumanSide_StripAnimation;

// Animations available on a single status LED
typedef enum {
	LED_HUMAN_LED_OFF,
	LED_HUMAN_LED_ON,
	LED_HUMAN_LED_BLINK,	// Toggles with the period given to LED_HumanSide_setLed
	LED_HUMAN_LED_ANIMATION_COUNT
} LED_HumanSide_LedAnimation;

// Status LEDs, in chain order after the strip
typedef enum {
	LED_HUMAN_READY,
	LED_HUMAN_ACTIVITY,
	LED_HUMAN_FAULT,
	LED_HUMAN_ALIVE,
	LED_HUMAN_SPARE_0,
	LED_HUMAN_SPARE_1,
	LED_HUMAN_SPARE_2,
	LED_HUMAN_SPARE_3,
	LED_HUMAN_LED_COUNT
} LED_HumanSide_Led;

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================
void LED_HumanSide_init					(void);
void LED_HumanSide_process				(void);

// =========================================================================
// ---------------------------- CONFIGURATION ------------------------------
// =========================================================================
void LED_HumanSide_setStrip				(LED_HumanSide_StripAnimation animation, uint8_t percent);
void LED_HumanSide_setLed				(LED_HumanSide_Led led, LED_HumanSide_LedAnimation animation, uint16_t period_ms);
void LED_HumanSide_setBrightness		(uint8_t percent);
void LED_HumanSide_startup				(void);

#endif
