// Road Side application
// Author: EFES project
// Read the sensors, handle the CAN protocol, control the motor and run the calibration

#ifndef APP_H_
#define APP_H_

#include <stdbool.h>
#include <stdint.h>

void	App_Init			(void);
void	App_Process			(void);

// Called from the nFAULT EXTI interrupt to latch the actuator fault
void	App_faultInterrupt	(void);

#endif // APP_H_
