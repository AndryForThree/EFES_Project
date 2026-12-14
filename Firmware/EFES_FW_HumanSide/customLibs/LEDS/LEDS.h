// Shift register LED chain driver
// Author: Andrea Viola
// ------------------------------------------------------------------------------------
// Drives a chain of 74HC595 on SPI, with the latch on a GPIO and the shared
// active-low OE on a PWM channel.
//
// The driver only moves bits: it knows the chain length, but not what every bit
// drives. LEDS_write stores the frame, and LEDS_process sends it only when it
// differs from the last latched one. Brightness is a global PWM on OE, so it
// dims the whole chain at once.
//
// LEDS_process must be called from the main loop. The SPI bus is shared with
// other devices: LEDS_spi_busy tells when this driver owns it.
// ====================================================================================

#ifndef LEDS_H
#define LEDS_H

#include <stdbool.h>
#include <stdint.h>

// Number of bits in the chain (two 74HC595)
#define LEDS_CHAIN_BITS		16

// Latch (RCLK) pin of the shift registers
#define LEDS_LATCH_PORT		LED_ShiftReg_storageRegClock_GPIO_Port
#define LEDS_LATCH_PIN		LED_ShiftReg_storageRegClock_Pin

// Timer channel that drives the active-low OE
#define LEDS_PWM_TIMER		TIM17
#define LEDS_PWM_CHANNEL	PWM_CH1

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================
void LEDS_init				(void);

// =========================================================================
// ------------------------------ OUTPUT -----------------------------------
// =========================================================================
void LEDS_write				(uint16_t frame);
void LEDS_set_brightness	(uint8_t percent);	// Global brightness (0 to 100%)

// =========================================================================
// ----------------------------- SCHEDULING --------------------------------
// =========================================================================
void LEDS_process			(void);
bool LEDS_spi_busy			(void);
bool LEDS_needs_process		(void);

#endif
