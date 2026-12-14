#include "LED_HumanSide.h"
#include "LEDS.h"
#include "main.h"

_Noreturn void Error_Handler(void);

#define LED_HUMAN_FULL_PERCENT		100
#define LED_HUMAN_STRIP_LEDS		8
#define LED_HUMAN_STRIP_RED_MASK	0xC0
#define LED_HUMAN_STRIP_FAULT_MASK	0xC3
#define LED_HUMAN_LEDS_FIRST_BIT	8

// Full period of the red blink in the fill animation, lit for the first half
#define LED_HUMAN_FILL_BLINK_MS			260

#define LED_HUMAN_WAVE_STEP_MS			140
#define LED_HUMAN_F1_STEP_MS			100

// Startup animation
#define LED_HUMAN_STARTUP_FADE_IN_MS		700
#define LED_HUMAN_STARTUP_PULSE_HALF_MS		350
#define LED_HUMAN_STARTUP_PULSE_COUNT		3
#define LED_HUMAN_STARTUP_PULSE_MIN_PCT		70
#define LED_HUMAN_STARTUP_HOLD_MS			250
#define LED_HUMAN_STARTUP_FADE_OUT_MS		700

// Wave: the center pair opens to the full strip, then the center turns off
// and only the outer LEDs stay lit. The second half runs the cycle backwards
static const uint8_t wave_frames[] = {
	0x18, 0x3C, 0x7E, 0xFF,
	0xE7, 0xC3, 0x81,
	0xC3, 0xE7, 0xFF, 0x7E, 0x3C
};

// F1: every pattern is played inverted after its own flips, so the vector holds
// both the lit and the inverted version of each pattern
static const uint8_t f1_frames[] = {
	0xAA, 0x55,
	0xCC, 0x33,
	0xF0, 0x0F,
	0x81, 0x7E
};

#define LED_HUMAN_WAVE_STEPS	(sizeof(wave_frames) / sizeof(wave_frames[0]))
#define LED_HUMAN_F1_STEPS		(sizeof(f1_frames) / sizeof(f1_frames[0]))

// Struct that defines the state of a single LED
typedef struct {
	LED_HumanSide_LedAnimation	animation;		// Animation currently applied
	uint16_t					period_ms;		// Blink period
	uint32_t					changed_at_ms;	// When the animation was set
} LED_HumanSide_LedState;

// Strcut that define the runtime state of the LED Strip
typedef struct {
	LED_HumanSide_StripAnimation	animation;		// Animation currently applied
	uint8_t						percent;		// Fill percentage
	uint32_t					changed_at_ms;	// When the animation was set
} LED_HumanSide_StripState;

// Runtime state of the LEDs of Human Side
static LED_HumanSide_LedState	led_states[LED_HUMAN_LED_COUNT];	// State of each single LED outside the strip
static LED_HumanSide_StripState	strip;								// State of the strip
static uint8_t					max_brightness;						// Max brightness imposed by the User
static uint16_t					applied_frame;						// 
static bool						startup_active;						// 
static uint32_t					startup_start_ms;					// 

// =========================================================================
// ---------------------------- PRIVATE HELPER -----------------------------
// =========================================================================

static void writeFrame(uint16_t frame) {
	if (frame == applied_frame) {
		return;
	}
	applied_frame = frame;
	LEDS_write(frame);
}

static void applyBrightness(uint32_t percent) {
	LEDS_set_brightness((uint8_t)(percent * max_brightness / LED_HUMAN_FULL_PERCENT));
}

// Define the current frame for the LED strip on FILL mode
static uint16_t stripFillFrame(uint32_t now) {
	// Define how many segmests should be ON (depend on the percent of the strip)
	// with round to the nearest
	uint8_t segments = ((uint32_t)strip.percent * LED_HUMAN_STRIP_LEDS +
		LED_HUMAN_FULL_PERCENT / 2) / LED_HUMAN_FULL_PERCENT;
	
	// Define the LED mask which defines the state of each single led
	uint16_t frame = (1 << segments) - 1;

	// The red LEDs blink as soon as at least one of them is ON
	if ((frame & LED_HUMAN_STRIP_RED_MASK) == 0) {
		return frame;
	}

	// At least one RED LED of the Strip is ON, blink the REDS
	// LEDs blink with total period of LED_HUMAN_FILL_BLINK_MS
	uint32_t elapsed_ms = now - strip.changed_at_ms;
	if ((elapsed_ms % LED_HUMAN_FILL_BLINK_MS) >= (LED_HUMAN_FILL_BLINK_MS / 2)) {
		// Turn OFF the Red LEDs that should be on following the only strip fill percentage
		// because of the blinking
		frame &= ~LED_HUMAN_STRIP_RED_MASK;
	}
	return frame;
}

// Define the current frame for the LED strip on WAVE and F1 mode
static uint16_t stripSequenceFrame(const uint8_t* frames, uint32_t count, uint32_t step_ms, uint32_t now) {
	// Define how much time passed from the start of the Animation
	uint32_t elapsed_ms = now - strip.changed_at_ms;

	// Define the frame, considering that the animation frames should be activated
	// for a time of "step_ms" beafore swiyching to the next
	return frames[(elapsed_ms / step_ms) % count];
}

static uint16_t stripFrame(uint32_t now) {
	switch (strip.animation) {
		case LED_HUMAN_STRIP_FILL:
			return stripFillFrame(now);
		case LED_HUMAN_STRIP_WAVE:
			return stripSequenceFrame(wave_frames, LED_HUMAN_WAVE_STEPS, LED_HUMAN_WAVE_STEP_MS, now);
		case LED_HUMAN_STRIP_F1:
			return stripSequenceFrame(f1_frames, LED_HUMAN_F1_STEPS, LED_HUMAN_F1_STEP_MS, now);
		case LED_HUMAN_STRIP_FAULT:
			return LED_HUMAN_STRIP_FAULT_MASK;
		default:
			return 0;
	}
}

// Define if a single LED should be ON right now
static bool ledIsOn(const LED_HumanSide_LedState* ledState, uint32_t now) {
	if (ledState->animation == LED_HUMAN_LED_ON) {
		return true;
	}
	if (ledState->animation == LED_HUMAN_LED_BLINK) {
		// Blink the LED at the required frequency
		uint32_t elapsed_ms = now - ledState->changed_at_ms;
		return (elapsed_ms % ledState->period_ms) < (ledState->period_ms / 2);
	}
	return false;
}

// Linear pulse: brightness falls to the minimum and comes back up
static uint32_t startUp_PulsePercent(uint32_t local_ms) {
	uint32_t half_ms = LED_HUMAN_STARTUP_PULSE_HALF_MS;
	uint32_t depth = LED_HUMAN_FULL_PERCENT - LED_HUMAN_STARTUP_PULSE_MIN_PCT;

	if (local_ms < half_ms) {
		return LED_HUMAN_FULL_PERCENT - depth * local_ms / half_ms;
	}
	return LED_HUMAN_STARTUP_PULSE_MIN_PCT +
		depth * (local_ms - half_ms) / half_ms;
}

static void processStartup(uint32_t now) {
	uint32_t elapsed_ms	= now - startup_start_ms;
	uint32_t pulse_end_ms = LED_HUMAN_STARTUP_FADE_IN_MS +
		LED_HUMAN_STARTUP_PULSE_HALF_MS * 2 * LED_HUMAN_STARTUP_PULSE_COUNT;
	uint32_t hold_end_ms = pulse_end_ms + LED_HUMAN_STARTUP_HOLD_MS;
	uint32_t end_ms = hold_end_ms + LED_HUMAN_STARTUP_FADE_OUT_MS;

	if (elapsed_ms >= end_ms) {
		// Give the control back to the App configuration
		startup_active = false;
		applyBrightness(LED_HUMAN_FULL_PERCENT);
		return;
	}

	uint32_t percent;
	if (elapsed_ms < LED_HUMAN_STARTUP_FADE_IN_MS) {
		percent = elapsed_ms * LED_HUMAN_FULL_PERCENT / LED_HUMAN_STARTUP_FADE_IN_MS;
	} else if (elapsed_ms < pulse_end_ms) {
		uint32_t pulse_ms = LED_HUMAN_STARTUP_PULSE_HALF_MS * 2;
		percent = startUp_PulsePercent((elapsed_ms - LED_HUMAN_STARTUP_FADE_IN_MS) % pulse_ms);
	} else if (elapsed_ms < hold_end_ms) {
		percent = LED_HUMAN_FULL_PERCENT;
	} else {
		percent = LED_HUMAN_FULL_PERCENT -
			(elapsed_ms - hold_end_ms) * LED_HUMAN_FULL_PERCENT / LED_HUMAN_STARTUP_FADE_OUT_MS;
	}

	writeFrame(0xFFFF);
	applyBrightness(percent);
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void LED_HumanSide_init(void) {
	strip.animation			= LED_HUMAN_STRIP_OFF;
	strip.percent			= 0;
	strip.changed_at_ms		= 0;

	for (uint8_t i = 0; i < LED_HUMAN_LED_COUNT; i++) {
		led_states[i].animation		= LED_HUMAN_LED_OFF;
		led_states[i].period_ms		= 0;
		led_states[i].changed_at_ms	= 0;
	}

	max_brightness		= LED_HUMAN_FULL_PERCENT;
	applied_frame		= 0;
	startup_active		= false;
	startup_start_ms	= 0;
}

void LED_HumanSide_process(void) {
	uint32_t now = HAL_GetTick();

	// If the startup animation is active, just execute that one
	if (startup_active) {
		processStartup(now);
		return;
	}

	// If thereis no StartUp animation, define the state of each led, 
	// and if different from the previous itareation, communicate it to LED
	// driver
	
	// Compute the state of the LED Strip
	uint16_t frame = stripFrame(now);

	// COmpute the state of each LED (ON or OFF)
	for (uint8_t i = 0; i < LED_HUMAN_LED_COUNT; i++) {
		if (ledIsOn(&led_states[i], now)) {
			frame |= (uint16_t)1 << (LED_HUMAN_LEDS_FIRST_BIT + i);
		}
	}

	// APply the frame only if different from the previous one
	writeFrame(frame);

	// Apply the User selected brightness
	applyBrightness(LED_HUMAN_FULL_PERCENT);
}

void LED_HumanSide_setStrip(LED_HumanSide_StripAnimation animation, uint8_t percent) {
	if (	(unsigned)animation >= LED_HUMAN_STRIP_COUNT	||	// Animation must exist
			percent > LED_HUMAN_FULL_PERCENT) {				// Percentage is 0 to 100
		Error_Handler();
	}

	if (animation != strip.animation) {
		strip.animation			= animation;
		strip.changed_at_ms		= HAL_GetTick();
	}
	strip.percent = percent;
}

void LED_HumanSide_setLed(LED_HumanSide_Led led, LED_HumanSide_LedAnimation animation,
	uint16_t period_ms) {
	if (	(unsigned)led >= LED_HUMAN_LED_COUNT								||	// LED must exist
			(unsigned)animation >= LED_HUMAN_LED_ANIMATION_COUNT				||	// Animation must exist
			(animation == LED_HUMAN_LED_BLINK && period_ms < 2)) {					// Blink needs a period
		Error_Handler();
	}

	LED_HumanSide_LedState* state = &led_states[led];
	if (animation != state->animation) {
		state->animation		= animation;
		state->changed_at_ms	= HAL_GetTick();
	}
	state->period_ms = period_ms;
}

void LED_HumanSide_setBrightness(uint8_t percent) {
	if (percent > LED_HUMAN_FULL_PERCENT) {
		Error_Handler();
	}
	max_brightness = percent;
}

void LED_HumanSide_startup(void) {
	startup_active		= true;
	startup_start_ms	= HAL_GetTick();
}
