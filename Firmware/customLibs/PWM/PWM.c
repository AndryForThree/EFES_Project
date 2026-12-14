#include "PWM.h"

#include <stdbool.h>
#include <stddef.h>

_Noreturn void Error_Handler(void);

// Use at least two timer ticks per 0.1% duty step (which is the DC step used
// by this library) to reduce rounding error
#define PWM_MIN_PERIOD_TICKS	2000

typedef struct {
	TIM_TypeDef*	timer;				// Pointer to the Timer	
	uint32_t 		clock_mask;			// Mask to abilitate this peripheral Clock (on RCC)
	bool 			on_apb2;			// Bus APB of the Timer (needed to know what Clock source is used)
	uint8_t 		channel_count;		// Number of available PWM channels in the Timer periph.
	bool 			isInit;				// Is this Timer Periph. isInit?
	uint8_t 		isInit_channels;	// Mask to select what PWM channels are isInit in this Timer Periph.
} PWM_Timer;

// Prepare the Timer struct with the data known in advance (Timers with PWM, number of PWMs
// APB bus and Clock Mask to enable Clock on RCC)
static PWM_Timer timers[] = {
	{
		.timer = TIM1,
		.clock_mask = 1 << 11,
		.on_apb2 = true,
		.channel_count = 4,
	},
	{
		.timer = TIM2,
		.clock_mask = 1 << 0,
		.on_apb2 = false,
		.channel_count = 4,
	},
	{
		.timer = TIM3,
		.clock_mask = 1 << 1,
		.on_apb2 = false,
		.channel_count = 4,
	},
	{
		.timer = TIM4,
		.clock_mask = 1 << 2,
		.on_apb2 = false,
		.channel_count = 4,
	},
	{
		.timer = TIM8,
		.clock_mask = 1 << 13,
		.on_apb2 = true,
		.channel_count = 4,
	},
	{
		.timer = TIM15,
		.clock_mask = 1 << 16,
		.on_apb2 = true,
		.channel_count = 2,
	},
	{
		.timer = TIM16,
		.clock_mask = 1 << 17,
		.on_apb2 = true,
		.channel_count = 1,
	},
	{
		.timer = TIM17,
		.clock_mask = 1 << 18,
		.on_apb2 = true,
		.channel_count = 1,
	},
};

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

// Search throughg the available PWM Timers, in order to find the the input
// timer. If no timer is found, return a NULL pointer
static PWM_Timer* PWM_findTimer(TIM_TypeDef* timer) {
	for (size_t i = 0; i < (sizeof(timers) / sizeof(timers[0])); i++) {
		if (timers[i].timer == timer) {
			return &timers[i];
		}
	}
	return NULL;
}

static uint32_t PWM_channelMask(PWM_Channel channel) {
	return 1 << (channel - PWM_CH1);
}

static bool PWM_hasMainOutputEnable(TIM_TypeDef* timer) {
	return timer == TIM1 || timer == TIM8 || timer == TIM15 ||
		timer == TIM16 || timer == TIM17;
}

static volatile uint32_t* PWM_modeRegister(TIM_TypeDef* timer, PWM_Channel channel) {
	// Select what Timer Reg. configure the requested channel (CH1 and CH2 are 
	// configured by CCMR1, while CH3 and CH4 are configured by CCMR2)
	if (channel <= PWM_CH2) {
		return &timer->CCMR1;
	}
	return &timer->CCMR2;
}

static bool PWM_hasActiveOutput(const PWM_Timer* state) {
	// Of the two modes we use, only PWM mode 1 sets OCxM[1]
	const uint32_t mode1 = state->timer->CCMR1;
	if (	(mode1 & (1 << 5)) != 0							||	// CH1 is in PWM mode
			(state->channel_count > 1 && (mode1 & (1 << 13)) != 0)) {	// CH2 is in PWM mode
		return true;
	}
	if (state->channel_count > 2) {
		const uint32_t mode2 = state->timer->CCMR2;
		return	(mode2 & (1 << 5)) != 0		||	// CH3 is in PWM mode
				(mode2 & (1 << 13)) != 0;		// CH4 is in PWM mode
	}
	return false;
}

static uint32_t PWM_timerClockHz(const PWM_Timer* state) {
	const uint32_t clock_config = RCC->CFGR;
	uint32_t apb_prescaler;
	if (state->on_apb2) {
		apb_prescaler = (clock_config >> 11) & 0x7;	// PPRE2
	} else {
		apb_prescaler = (clock_config >> 8) & 0x7;	// PPRE1
	}

	// Timer clock is PCLK at divide-by-one and twice PCLK otherwise
	if (apb_prescaler < 4) {
		return SystemCoreClock;
	}
	return SystemCoreClock >> (apb_prescaler - 4);
}

// =========================================================================
// ------------------------------- PUBLIC API ------------------------------
// =========================================================================

void PWM_init(TIM_TypeDef* timer, uint32_t frequency_hz) {
	// Sanity check on input parameters
	// Check if the Timer has PWM channels configurable
	PWM_Timer* state = PWM_findTimer(timer);
	if (	state == NULL		||	// Timer pointer must match a supported timer
			state->isInit		||	// Timer can only be initialized once
			frequency_hz == 0) {	// Frequency must be positive
		Error_Handler();
	}

	// Retrive the Input clock for the Timer
	uint32_t timer_clock_hz = PWM_timerClockHz(state);
	
	// Check if the selected PWM frequency can be handled with sufficient 
	// Duty Cycle precision
	if (frequency_hz > (timer_clock_hz / PWM_MIN_PERIOD_TICKS)) {
		Error_Handler();
	}

	// Compute the Prescaler that guarantees the requested PWM frequency, when the
	// ARR is set to the requested value (PWM_MIN_PERIOD_TICKS, to preserve DC 
	// selection precision)
	// f_pwm = timer_clock_hz / ((PSC + 1) * (ARR + 1))
	//	--> PSC = timer_clock_hz / (f_pwm * (ARR + 1)) - 1
	// PSC should be rounded to the lower value, in order to guarantee a better DC
	// selection precision (basically ARR must be selected to a bigger number than
	// the target one)
	const uint32_t target_ARR = PWM_MIN_PERIOD_TICKS - 1;
	const uint64_t denominator = (uint64_t)frequency_hz * (target_ARR + 1);
	uint32_t prescaler = timer_clock_hz / denominator - 1;
	if (prescaler > UINT16_MAX) {
		prescaler = UINT16_MAX;
	}

	// Compute the actual ARR value to guarantee the target frequency, with the selected
	// prescaler
	// ARR + 1 = timer_clock_hz / (f_pwm * (PSC + 1))
	// ARR = round(timer_clock_hz / (f_pwm * (PSC + 1))) - 1
	// Round ARR + 1 to the nearest counter tick
	const uint64_t scaled_frequency_hz	= (uint64_t)frequency_hz * (prescaler + 1);
	const uint32_t ARR					= ((timer_clock_hz + scaled_frequency_hz / 2) / scaled_frequency_hz) - 1;

	// Sanity check on the computed ARR
	if (	ARR >= UINT16_MAX				||	// Leave room for CCR at 100% duty
			ARR < PWM_MIN_PERIOD_TICKS - 1) {	// Keep the required duty resolution
		Error_Handler();
	}

	// Define the RCC registers to be accessed to setup the current Timer
	volatile uint32_t* clock_enable;
	volatile uint32_t* reset;
	if (state->on_apb2) {
		clock_enable	= &RCC->APB2ENR;
		reset			= &RCC->APB2RSTR;
	} else {
		clock_enable	= &RCC->APB1ENR1;
		reset			= &RCC->APB1RSTR1;
	}

	// Enable the clock and wait one cycle to make sure the clock on the Timer Periph.
	// is active (see datasheet)
	*clock_enable	|= state->clock_mask;
	(void)*clock_enable;

	// Pulse the RCC Timer reset, to make sure the Periph. starts from a reset state!
	*reset			|= state->clock_mask;
	*reset 			&= ~state->clock_mask;

	// Setup the Timer registers, in order to generated the expected PWM frequency
	// All the bits in the Control Registers are suitable for this application in their
	// reset state, so no need to rewrite them
	timer->PSC = prescaler;			// Prescaler
	timer->ARR = ARR;				// Auto-Reload register
	// Ask the timer to generate an immediate Update Event, to loads PSC and ARR immediatley
	timer->EGR = (1 << 0);

	// If the Timer has an enable for its Ouput signals, enable it
	if (PWM_hasMainOutputEnable(timer)) {
		timer->BDTR |= (1 << 15); 	// MOE enables the main outputs
	}

	// Set the current timer as initialized!!
	state->isInit = true;
}

void PWM_initChannel(TIM_TypeDef* timer, PWM_Channel channel) {
	// Sanity check on input parameters
	// Check if the Timer has PWM channels configurable
	PWM_Timer* state = PWM_findTimer(timer);

	if (	state == NULL											||	// Timer pointer must match a supported timer
			!state->isInit											||	// Timer must be isInit
			channel < PWM_CH1										||	// Channel numbers start at CH1
			(unsigned)channel > state->channel_count				||	// Channel must exist on this timer
			(state->isInit_channels & PWM_channelMask(channel)) != 0) {	// Channel can only be isInit once
		Error_Handler();
	}

	volatile uint32_t* mode = PWM_modeRegister(timer, channel);

	// Each CCMR contains two channels, with the second shifted by eight bits
	const uint32_t shift = ((channel - PWM_CH1) % 2) * 8;

	// Configure the PWM functionalities
	*mode |=	(0x4 << (shift + 4))	|	// OCxM = 100: keep the channel inactive until start
				(1 << (shift + 3));			// OCxPE: CCR, when modified, is loaded at the next update event (when the ARR is reached)

	// Set the selected channel as initialized
	state->isInit_channels |= PWM_channelMask(channel);
}

void PWM_start(TIM_TypeDef* timer, PWM_Channel channel) {
	const PWM_Timer* state = PWM_findTimer(timer);
	if (	state == NULL											||	// Timer pointer must match a supported timer
			!state->isInit											||	// Timer must be isInit
			channel < PWM_CH1										||	// Channel numbers start at CH1
			(unsigned)channel > state->channel_count				||	// Channel must exist on this timer
			(state->isInit_channels & PWM_channelMask(channel)) == 0) {	// Channel must be isInit
		Error_Handler();
	}

	// Define the enable bit of the requested PWM channel
	const uint32_t enable = 1 << (4 * (channel - PWM_CH1));	// CCxE is at bit 0, 4, 8 or 12

	
	volatile uint32_t* mode = PWM_modeRegister(timer, channel);
	const uint32_t shift = ((channel - PWM_CH1) % 2) * 8;

	// Load the duty and reset CNT only when starting the timer
	const bool timer_running = (timer->CR1 & (1 << 0)) != 0;	// CEN
	if (!timer_running) {
		timer->EGR = (1 << 0);	// Ask the timer to generate an immediate Update Event, to load CCR immediately
	}

	// Select PWM mode 1 and enable the requested pin
	*mode =	(*mode & ~(0x7U << (shift + 4)))	|	// Clear the old OCxM value
			(0x6 << (shift + 4));					// OCxM = 110: drive HIGH while CNT < CCR
	timer->CCER |= enable;							// CCxE lets the PWM drive the pin
	
	// Start the counter only if the the timer wasn't alreay running
	if (!timer_running) {
		timer->CR1 |= (1 << 0);	// CEN starts the counter
	}
}

void PWM_stop(TIM_TypeDef* timer, PWM_Channel channel) {
	const PWM_Timer* state = PWM_findTimer(timer);
	if (	state == NULL											||	// Timer pointer must match a supported timer
			!state->isInit											||	// Timer must be isInit
			channel < PWM_CH1										||	// Channel numbers start at CH1
			(unsigned)channel > state->channel_count				||	// Channel must exist on this timer
			(state->isInit_channels & PWM_channelMask(channel)) == 0) {	// Channel must be isInit
		Error_Handler();
	}

	volatile uint32_t* mode = PWM_modeRegister(timer, channel);
	const uint32_t shift = ((channel - PWM_CH1) % 2) * 8;

	// If the PWM was already stopped, this is a mis-use, and so generate an error
	if ((*mode & (0x7U << (shift + 4))) != (0x6U << (shift + 4))) {
		Error_Handler();
	}

	// Stop the PWM
	*mode =	(*mode & ~(0x7U << (shift + 4)))	|	// Clear the old OCxM value
			(0x4 << (shift + 4));					// OCxM = 100: drive the PWM Pin LOW

	// Stop the Timer counter when there is no more PWM active on it
	if (!PWM_hasActiveOutput(state)) {
		timer->CR1 &= ~(1U << 0); // Clear CEN (general timer enable)
	}
}

void PWM_setDuty(TIM_TypeDef* timer, PWM_Channel channel, uint32_t duty_permille) {
	const PWM_Timer* state = PWM_findTimer(timer);
	if (	state == NULL												||	// Timer pointer must match a supported timer
			!state->isInit												||	// Timer must be isInit
			channel < PWM_CH1											||	// Channel numbers start at CH1
			(unsigned)channel > state->channel_count					||	// Channel must exist on this timer
			(state->isInit_channels & PWM_channelMask(channel)) == 0	||	// Channel must be isInit
			duty_permille > PWM_MAX_DUTY_PERMILLE) {						// Duty must be between 0% and 100%
		Error_Handler();
	}

	// PWM mode 1 is active while CNT < CCR
	// CCR = round((ARR + 1) * duty_permille / 1000)
	const uint32_t period_ticks = timer->ARR + 1;
	const uint32_t compare = (period_ticks * duty_permille + PWM_MAX_DUTY_PERMILLE / 2)
		/ PWM_MAX_DUTY_PERMILLE;

	switch (channel) {
		case PWM_CH1:
			timer->CCR1 = compare;
			break;
		case PWM_CH2:
			timer->CCR2 = compare;
			break;
		case PWM_CH3:
			timer->CCR3 = compare;
			break;
		case PWM_CH4:
			timer->CCR4 = compare;
			break;
	}
}
