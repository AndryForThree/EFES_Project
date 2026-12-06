#ifndef LEDS_H
#define LEDS_H

#include <stdbool.h>
#include <stdint.h>

// Define the pin name for the Latch pin of the Shift Register
#define LEDS_LATCH_PORT		LED_ShiftReg_storageRegClock_GPIO_Port
#define LEDS_LATCH_PIN		LED_ShiftReg_storageRegClock_Pin
#define LEDS_PWM_TIMER		TIM17
#define LEDS_PWM_CHANNEL	PWM_CH1

// Output bits in the frame sent to U8 (high byte) and U9 (low byte)
typedef enum {
	LEDS_SPEED_0,
	LEDS_SPEED_1,
	LEDS_SPEED_2,
	LEDS_SPEED_3,
	LEDS_SPEED_4,
	LEDS_SPEED_5,
	LEDS_SPEED_6,
	LEDS_SPEED_7,
	LEDS_READY,
	LEDS_ACTIVITY,
	LEDS_FAULT,
	LEDS_ALIVE,
	LEDS_SPARE_0,
	LEDS_SPARE_1,
	LEDS_SPARE_2,
	LEDS_SPARE_3,
	LEDS_COUNT
} leds_id_t;

// Bit flags for the status byte. Combine them with |
enum {
	LEDS_STATUS_READY		= 1,
	LEDS_STATUS_ACTIVITY	= 1 << (LEDS_ACTIVITY - LEDS_READY),
	LEDS_STATUS_FAULT		= 1 << (LEDS_FAULT - LEDS_READY),
	LEDS_STATUS_ALIVE		= 1 << (LEDS_ALIVE - LEDS_READY),
	LEDS_STATUS_SPARE_0		= 1 << (LEDS_SPARE_0 - LEDS_READY),
	LEDS_STATUS_SPARE_1		= 1 << (LEDS_SPARE_1 - LEDS_READY),
	LEDS_STATUS_SPARE_2		= 1 << (LEDS_SPARE_2 - LEDS_READY),
	LEDS_STATUS_SPARE_3		= 1 << (LEDS_SPARE_3 - LEDS_READY)
};

void leds_init				(void);
void leds_process			(void);

void leds_set				(leds_id_t led, bool on);	// Individually control the state of a single LED
void leds_set_bar			(uint8_t segments);			// Controls all the 0 to 8 speed strip LEDs all at once
void leds_set_status		(uint8_t mask);				// Replace all status LEDs. Clear bits turn them off
void leds_set_brightness	(uint8_t percent);			// Set global brightness (0 to 100%)

// Schedule the shared SPI1 bus
bool leds_spi_busy			(void);
bool leds_needs_process		(void);

#endif
