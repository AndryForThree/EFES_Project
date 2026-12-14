// STM32G4 register-level PWM library
// Author: Andrea Viola
// Initialize the timer and channel before setting duty and enabling the output

#ifndef EFES_PWM_H
#define EFES_PWM_H

#include "stm32g4xx.h"

#define PWM_MAX_DUTY_PERMILLE	1000

typedef enum {
	PWM_CH1 = 1,
	PWM_CH2,
	PWM_CH3,
	PWM_CH4
} PWM_Channel;

// =========================================================================
// ------------------------ INITIALIZATION AND SETUP -----------------------
// =========================================================================
void PWM_init			(TIM_TypeDef* timer, uint32_t frequency_hz);
void PWM_initChannel	(TIM_TypeDef* timer, PWM_Channel channel);

// =========================================================================
// ----------------------------- OUTPUT CONTROL ----------------------------
// =========================================================================
void PWM_start		(TIM_TypeDef* timer, PWM_Channel channel);
void PWM_stop		(TIM_TypeDef* timer, PWM_Channel channel);
void PWM_setDuty	(TIM_TypeDef* timer, PWM_Channel channel, uint32_t duty_permille);

#endif
