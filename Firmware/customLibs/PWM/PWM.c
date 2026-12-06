#include "PWM.h"

#include <stdbool.h>
#include <stddef.h>

_Noreturn void Error_Handler(void);

typedef struct {
	TIM_TypeDef *timer;
	uint32_t clock_mask;
	bool on_apb2;
	uint8_t channel_count;
	bool initialized;
	uint8_t initialized_channels;
} PWM_Timer;

// RCC clock-enable and reset bits for each timer. Runtime fields start at zero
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

// ======================================================================================
// ----------------------------------- Private Helpers ----------------------------------
// ======================================================================================

static PWM_Timer *PWM_findTimer(TIM_TypeDef *timer) {
	for (size_t i = 0; i < sizeof(timers) / sizeof(timers[0]); ++i) {
		if (timers[i].timer == timer) {
			return &timers[i];
		}
	}

	Error_Handler();
}

static uint32_t PWM_requireOutput(TIM_TypeDef *timer, PWM_Channel channel) {
	const PWM_Timer *state = PWM_findTimer(timer);

	if (channel < PWM_CH1 || (unsigned)channel > state->channel_count) {
		Error_Handler();
	}

	const uint32_t channel_index = (unsigned)channel - PWM_CH1;
	if ((state->initialized_channels & (1 << channel_index)) == 0) {
		Error_Handler();
	}

	// CC1E starts at bit 0. Output enable bits are four bits apart
	return 1 << (4 * channel_index);
}

static bool PWM_hasMainOutputEnable(TIM_TypeDef *timer) {
	return timer == TIM1 || timer == TIM8 || timer == TIM15 ||
		timer == TIM16 || timer == TIM17;
}



// ======================================================================================
// ------------------------------------ Public API --------------------------------------
// ======================================================================================


void PWM_init(TIM_TypeDef *timer, uint32_t prescaler, uint32_t period_ticks) {
	PWM_Timer *state = PWM_findTimer(timer);
	uint32_t max_period_ticks;
	if (timer == TIM2) {
		max_period_ticks = UINT32_MAX;
	} else {
		max_period_ticks = UINT16_MAX;
	}

	// Keep ARR nonzero and leave room for CCR = ARR + 1 at 100% duty
	if (state->initialized || prescaler > UINT16_MAX ||
		period_ticks < 2 || period_ticks > max_period_ticks) {
		Error_Handler();
	}

	volatile uint32_t *clock_enable;
	volatile uint32_t *reset;
	if (state->on_apb2) {
		clock_enable = &RCC->APB2ENR;
		reset = &RCC->APB2RSTR;
	} else {
		clock_enable = &RCC->APB1ENR1;
		reset = &RCC->APB1RSTR1;
	}

	// Enable the clock, then pulse the matching reset bit
	*clock_enable |= state->clock_mask;
	(void)*clock_enable;
	*reset |= state->clock_mask;
	*reset &= ~state->clock_mask;

	timer->CR1 = 1 << 7; // ARPE enables ARR preload
	timer->PSC = prescaler;
	timer->ARR = period_ticks - 1;
	timer->EGR = 1 << 0; // UG loads PSC and ARR before start

	state->initialized = true;
}

void PWM_initChannel(TIM_TypeDef *timer, PWM_Channel channel) {
	PWM_Timer *state = PWM_findTimer(timer);

	if (!state->initialized || channel < PWM_CH1 || (unsigned)channel > state->channel_count) {
		Error_Handler();
	}

	const uint32_t channel_index = (unsigned)channel - PWM_CH1;
	const uint32_t channel_bit = 1 << channel_index;
	if ((state->initialized_channels & channel_bit) != 0) {
		Error_Handler();
	}

	volatile uint32_t *mode;
	if (channel <= PWM_CH2) {
		mode = &timer->CCMR1;
	} else {
		mode = &timer->CCMR2;
	}

	// Each CCMR contains two channels, with the second shifted by eight bits
	const uint32_t shift = (channel_index % 2) * 8;
	// OCxM selects PWM mode 1. OCxPE enables CCR preload
	*mode |= ((6 << 4) | (1 << 3)) << shift;

	state->initialized_channels |= channel_bit;
}

void PWM_start(TIM_TypeDef *timer, PWM_Channel channel) {
	const uint32_t enable = PWM_requireOutput(timer, channel);

	// Join an active timer without restarting its counter
	if ((timer->CCER & ((1 << 0) | (1 << 4) | (1 << 8) | (1 << 12))) != 0) {
		timer->CCER |= enable;
		return;
	}

	timer->EGR = 1 << 0; // UG loads the preloaded duty and resets CNT
	timer->CCER |= enable;
	if (PWM_hasMainOutputEnable(timer)) {
		timer->BDTR |= 1 << 15; // MOE enables the main outputs
	}
	timer->CR1 |= 1 << 0; // CEN starts the counter
}

void PWM_stop(TIM_TypeDef *timer, PWM_Channel channel) {
	const uint32_t enable = PWM_requireOutput(timer, channel);

	if ((timer->CCER & enable) == 0) {
		return;
	}

	timer->CCER &= ~enable;
	// Stop the counter when all four CCxE bits are clear
	if ((timer->CCER & ((1 << 0) | (1 << 4) | (1 << 8) | (1 << 12))) == 0) {
		timer->CR1 &= ~(1U << 0); // Clear CEN
		if (PWM_hasMainOutputEnable(timer)) {
			timer->BDTR &= ~(1U << 15); // Clear MOE
		}
	}
}

void PWM_setDuty(TIM_TypeDef *timer, PWM_Channel channel, uint32_t duty_permille) {
	(void)PWM_requireOutput(timer, channel);

	if (duty_permille > 1000) {
		Error_Handler();
	}

	// PWM mode 1 is active while CNT < CCR. Widen the product for TIM2
	const uint32_t period_ticks = timer->ARR + 1;
	const uint32_t compare = (uint32_t)(((uint64_t)period_ticks * duty_permille + 500) / 1000);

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
