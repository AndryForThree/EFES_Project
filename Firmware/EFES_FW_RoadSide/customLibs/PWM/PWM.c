#include "PWM.h"

#include <stdbool.h>
#include <stddef.h>

_Noreturn void Error_Handler(void);

typedef struct {
    TIM_TypeDef*	timer;					// Timer ID
    uint32_t		clockMask;				// 
    bool			onApb2;
    uint8_t			channelCount;
    bool			initialized;
    uint8_t			initializedChannels;
} PWM_Timer;

// =========================================================================
// ------------------------ PRIVATE HELPERS AND DATA -----------------------
// =========================================================================


static PWM_Timer pwmTimers[] = {
    {TIM1,	1 << 11,	true,	4U,	false,	0},
    {TIM2,	1 << 0,		false,	4U,	false,	0},
    {TIM3,	1 << 1,		false,	4U,	false,	0},
    {TIM4,	1 << 2,		false,	4U,	false,	0},
    {TIM8,	1 << 13,	true,	4U,	false,	0},
    {TIM15,	1 << 16,	true,	2U,	false,	0},
    {TIM16,	1 << 17,	true,	1U,	false,	0},
    {TIM17,	1 << 18,	true,	1U,	false,	0}
};

static PWM_Timer *PWM_findTimer(TIM_TypeDef *timer)
{
    for (size_t i = 0; i < sizeof(pwmTimers) / sizeof(pwmTimers[0]); ++i) {
        if (pwmTimers[i].timer == timer) {
            return &pwmTimers[i];
        }
    }

    Error_Handler();
}

static uint32_t PWM_requireOutput(TIM_TypeDef *timer, PWM_Channel channel)
{
    const PWM_Timer *state = PWM_findTimer(timer);

    if (channel < PWM_CH1 || (unsigned)channel > state->channelCount) {
        Error_Handler();
    }

    const uint32_t channelIndex = (unsigned)channel - PWM_CH1;
    if ((state->initializedChannels & (1UL << channelIndex)) == 0U) {
        Error_Handler();
    }

    // CC1E starts at bit 0. CC2E, CC3E and CC4E follow at four-bit intervals.
    return 1U << (4U * channelIndex);
}

static bool PWM_hasMainOutputEnable(TIM_TypeDef *timer)
{
    return timer == TIM1 || timer == TIM8 || timer == TIM15 ||
           timer == TIM16 || timer == TIM17;
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void PWM_init(TIM_TypeDef *timer, uint32_t prescaler, uint32_t periodTicks) {
    PWM_Timer *state = PWM_findTimer(timer);
    uint32_t maxPeriod = UINT16_MAX;
    if (timer == TIM2) {
    	maxPeriod = UINT32_MAX;
    }

    if (state->initialized		||	// Check if the Timer was already initilized as PWM
		prescaler > UINT16_MAX	||	// 
        periodTicks < 2			|| 	// 
		periodTicks > maxPeriod) {
        Error_Handler();
    }

	volatile uint32_t *clockEnable = &RCC->APB1ENR1;
	volatile uint32_t *reset = &RCC->APB1RSTR1;
	if (state->onApb2) {
		clockEnable = &RCC->APB2ENR;
		reset = &RCC->APB2RSTR;
	}

    // On STM32G431 each timer has the same bit position in ENR and RSTR.
    *clockEnable		|= state->clockMask;
    (void)*clockEnable;
    *reset				|= state->clockMask;
    *reset				&= ~state->clockMask;

    timer->CR1	=	1 << 7;   // ARPE: enable ARR preload in up-counting mode.
    timer->PSC	=	prescaler;
    timer->ARR	=	periodTicks - 1U;
    timer->EGR	=	1 << 0;   // UG: load PSC and ARR before start.

    state->initialized = true;
}

void PWM_initChannel(TIM_TypeDef *timer, PWM_Channel channel)
{
    PWM_Timer *state = PWM_findTimer(timer);

    if (!state->initialized || channel < PWM_CH1 || (unsigned)channel > state->channelCount) {
        Error_Handler();
    }

    const uint32_t channelIndex = (unsigned)channel - PWM_CH1;
    const uint32_t channelBit = 1UL << channelIndex;
    if ((state->initializedChannels & channelBit) != 0U) {
        Error_Handler();
    }

    // Each CCMR contains two channels, with the second shifted by eight bits.
    // The channel is still at its reset defaults (output, active high, CCR = 0).
    volatile uint32_t *mode = &timer->CCMR2;
    if (channel <= PWM_CH2) {
    	mode = &timer->CCMR1;
    }
    const uint32_t shift = (channelIndex % 2U) * 8U;
    // OCxM = 0b110 selects PWM mode 1. OCxPE enables CCR preload.
    *mode |= ((6U << 4) | (1U << 3)) << shift;

    state->initializedChannels |= channelBit;
}

void PWM_start(TIM_TypeDef *timer, PWM_Channel channel)
{
    const uint32_t enable = PWM_requireOutput(timer, channel);

    // CC1E through CC4E are at bits 0, 4, 8 and 12.
    if ((timer->CCER & ((1U << 0) | (1U << 4) | (1U << 8) | (1U << 12))) != 0U) {
        timer->CCER |= enable;
        return;
    }

    timer->EGR = 1U << 0;   // UG: transfer preloaded duty and restart CNT.
    timer->CCER |= enable;
    if (PWM_hasMainOutputEnable(timer)) {
        timer->BDTR |= 1U << 15;   // MOE: enable the main outputs.
    }
    timer->CR1 |= 1U << 0;  // CEN: start the counter.
}

void PWM_stop(TIM_TypeDef *timer, PWM_Channel channel)
{
    const uint32_t enable = PWM_requireOutput(timer, channel);

    if ((timer->CCER & enable) == 0U) {
        return;
    }

    timer->CCER &= ~enable;
    // Stop the counter when all four CCxE bits are clear.
    if ((timer->CCER & ((1U << 0) | (1U << 4) | (1U << 8) | (1U << 12))) == 0U) {
        timer->CR1 &= ~(1U << 0);  // CEN
        if (PWM_hasMainOutputEnable(timer)) {
            timer->BDTR &= ~(1U << 15);   // MOE
        }
    }
}

void PWM_setDuty(TIM_TypeDef *timer, PWM_Channel channel, uint32_t dutyPermille) {

    (void)PWM_requireOutput(timer, channel);
    
	// Check if the input Duty Cycle is valid
	if (dutyPermille > 1000) {
        Error_Handler();
    }

    // PWM mode 1 is active while CNT < CCR. Use 64 bits for TIM2 periods.
    const uint32_t periodTicks	= timer->ARR + 1U;
    const uint32_t compare		= (uint32_t)(((uint64_t)periodTicks * dutyPermille + 500U) / 1000U);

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
