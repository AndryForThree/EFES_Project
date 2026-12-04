/*	STM32G4 User Defined PWM Library
	Author: Andrea Viola
	----------------------------------------------------------------------------
	This is a user defined Library to control the PWM peripherals in a STM32G4, 
	which controls this peripheral ONLY at register level (no usage of HAL or
	other higher level instructions). The library takes advantage of the  

	
*/

#ifndef EFES_PWM_H
#define EFES_PWM_H

#include "stm32g4xx.h"

typedef enum {
    PWM_CH1 = 1,
    PWM_CH2,
    PWM_CH3,
    PWM_CH4
} PWM_Channel;

// Main outputs of TIM1/2/3/4/8 (CH1..4), TIM15 (CH1..2), TIM16/17 (CH1).
// The application selects the GPIO alternate functions and gives this module
// exclusive control of each PWM timer. Call from a single execution context.
// Invalid calls enter the application's Error_Handler().

// Initialize the timer once, after setting up the system clock. All channels
// share f_pwm = f_tim / ((prescaler + 1) * periodTicks).
// Prescaler is the raw PSC value (0..65535). Period is 2..65535 ticks
// (2..UINT32_MAX on TIM2), so CCR can represent 100% duty.
void PWM_init(TIM_TypeDef *timer, uint32_t prescaler, uint32_t periodTicks);

// Initialize an individual channel once, after PWM_init. It starts disabled
// with a duty of 0%. Each operation below requires an initialized channel.
void PWM_initChannel(TIM_TypeDef *timer, PWM_Channel channel);

// Enable one output. The first active channel starts the timer at CNT = 0.
// Additional channels join the current period, so their first pulse may be
// partial. Starting an already active channel leaves it running.
void PWM_start(TIM_TypeDef *timer, PWM_Channel channel);

// Disable one output, retaining its duty. The last active channel stops
// the timer. Stopping an already disabled channel has no effect.
void PWM_stop(TIM_TypeDef *timer, PWM_Channel channel);

// Duty is 0..1000 (0%..100%), rounded to the nearest counter tick. A new
// value is transferred at the next period boundary or first timer start.
void PWM_setDuty(TIM_TypeDef *timer, PWM_Channel channel, uint32_t dutyPermille);

#endif
