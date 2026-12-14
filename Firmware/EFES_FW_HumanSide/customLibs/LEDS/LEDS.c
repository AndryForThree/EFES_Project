#include "LEDS.h"
#include "PWM.h"
#include "SPI-Master.h"
#include "st7789_transport.h"

_Noreturn void Error_Handler(void);

#define LEDS_FULL_BRIGHTNESS	100
#define LEDS_PWM_FREQUENCY_HZ	1000

static SPI_Device*					led_device;
static bool							spi_active;
static uint8_t						tx[2];
static uint16_t						requested_frame;
static uint16_t						latched_frame;
static bool							frame_valid;
static uint8_t						requested_brightness;
static uint8_t						applied_brightness;

// =========================================================================
// ---------------------------- PRIVATE HELPER -----------------------------
// =========================================================================

static bool frame_ready(void) {
	return (!frame_valid || requested_frame != latched_frame) &&
		ST7789_TransportIsIdle();
}

// OE is active low, so its high duty is the LED off-time
static uint32_t off_duty_permille(uint8_t brightness) {
	return (LEDS_FULL_BRIGHTNESS - brightness) *
		(PWM_MAX_DUTY_PERMILLE / LEDS_FULL_BRIGHTNESS);
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void LEDS_init(void) {
	spi_active				= false;
	requested_frame			= 0;
	latched_frame			= 0;
	frame_valid				= false;
	requested_brightness	= LEDS_FULL_BRIGHTNESS;
	applied_brightness		= 0;

	if (led_device == NULL) {
		led_device = SPI_device_create(SPI1, LEDS_LATCH_PORT, LEDS_LATCH_PIN, 1313);
		SPI_device_setup_dma(led_device, DMA1_Channel3, DMA1_Channel4);
	}

	// CubeMX sets the pin alternate function. The PWM library owns the timer
	PWM_init(LEDS_PWM_TIMER, LEDS_PWM_FREQUENCY_HZ);
	PWM_initChannel(LEDS_PWM_TIMER, LEDS_PWM_CHANNEL);

	// Hold active-low OE high until the first frame is latched
	PWM_setDuty(LEDS_PWM_TIMER, LEDS_PWM_CHANNEL, PWM_MAX_DUTY_PERMILLE);
	PWM_start(LEDS_PWM_TIMER, LEDS_PWM_CHANNEL);
}

void LEDS_write(uint16_t frame) {
	requested_frame = frame;
}

void LEDS_set_brightness(uint8_t percent) {
	if (percent > LEDS_FULL_BRIGHTNESS) {
		Error_Handler();
	}
	requested_brightness = percent;
}

void LEDS_process(void) {
	bool was_active = spi_active;
	if (was_active && !SPI_DMA_busy(led_device)) {
		// RCK latches on the rising edge. Hold it high until the next transfer
		SPI_deselect(led_device);
		latched_frame = ((uint16_t)tx[0] << 8) | tx[1];
		frame_valid = true;
		spi_active = false;
	}

	if (frame_valid && applied_brightness != requested_brightness) {
		PWM_setDuty(LEDS_PWM_TIMER, LEDS_PWM_CHANNEL,
			off_duty_permille(requested_brightness));
		applied_brightness = requested_brightness;
	}

	// Give the display a turn after releasing SPI1
	if (was_active || !frame_ready() || !SPI_select(led_device)) {
		return;
	}

	// Send the far register first. The DMA buffer stays fixed through the latch
	tx[0] = requested_frame >> (LEDS_CHAIN_BITS / 2);
	tx[1] = (uint8_t)requested_frame;
	spi_active = true;
	SPI_DMA_send(led_device, tx, sizeof(tx));
}

bool LEDS_spi_busy(void) {
	return spi_active;
}

bool LEDS_needs_process(void) {
	if (frame_valid && applied_brightness != requested_brightness) {
		return true;
	}
	if (spi_active) {
		return !SPI_DMA_busy(led_device);
	}
	return frame_ready();
}
