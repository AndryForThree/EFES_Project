#include "DRV8874.h"

#include "main.h"
#include "adc.h"
#include "EFES_ADC.h"

#include <limits.h>
#include <stddef.h>

// Application misuse is fatal; the project's Error_Handler must never return
_Noreturn void Error_Handler(void);

// =========================================================================
// --------------------------- Road Side hardware ------------------------
// Road Side hardware - configure CubeMX and the mapping defines in DRV8874.h
// =========================================================================

// PWM_init and PWM_initChannel are one-time operations in the PWM library
static bool DRV8874_pwmInitialized = false;

// Variables controlled by Interrupt Handlers
static volatile bool DRV8874_faultActive = false;		// Is the DRV8874 in fault?



// =========================================================================
// --------------------------- Private helpers ---------------------------
// =========================================================================

// Private helpers prototypes
static void	DRV8874_checkInitialized		(DRV8874_Object* dev);
static void	DRV8874_validateConfig			(void);



static void DRV8874_checkInitialized(DRV8874_Object* dev) {
	if (	dev == NULL	||			// Instance pointer must be valid
			!dev->initialized) {	// Driver must be initialized
		Error_Handler();
	}
}

static void DRV8874_validateConfig(void) {
	if(	(DRV8874_CURRENT_MODE >= DRV8874_IMODE_COUNT)	||	// Check if the current mode is one of the available ones
		(DRV8874_VREF_FULL_SCALE_MV <= 0)				||	// Check if the VREF HIGH Voltage is > 0 is
		(DRV8874_VREF_FILTER_R_OHM <= 0)				||	// Check if there are valid config for the VREF RC filter
		(DRV8874_VREF_FILTER_C_NF <= 0)					||	// Check if there are valid config for the VREF RC filter
		(DRV8874_VREF_SETTLE_TAU_COUNT <= 0)				// Check if the RC Tau value is valid
	) {
		Error_Handler();
	}

	// Check if the Timer frequency is compatible with the Maximum frequency that the DRV8874
	// can handle (DRVDRV8874_PWM_MAX_KHZ)
	if (	DRV8874_PWM_FREQUENCY_HZ <= 0							||	// Frequency must be positive
			DRV8874_PWM_FREQUENCY_HZ > DRV8874_PWM_MAX_KHZ * 1000) {	// Stay within the DRV8874 limit
		Error_Handler();
	}
}

// =========================================================================
// ------------------------------ Public API -----------------------------
// =========================================================================

void DRV8874_init(DRV8874_Object* dev, DRV8874_ControlMode controlMode, DRV8874_PwmOffMode pwmOffMode, uint32_t currentLimit_mA) {
	// NULL check on input pointers
	// Check that the input configuration are known!
	if (	dev == NULL								||	// Instance pointer must be valid
			controlMode >= DRV8874_CONTROL_COUNT	||	// Control mode must be known
			pwmOffMode >= DRV8874_PWM_OFF_COUNT) {		// PWM off mode must be known
		Error_Handler();
	}

	// Check that the compile time parameters are valid and possible to implement in DRV8874
	DRV8874_validateConfig();

	// Put the DRV8874 in sleep before setting all its control inputs (some inputs are sampled
	// only at wake up after a sleep)
	HAL_GPIO_WritePin(DRV8874_SLEEP_PORT, DRV8874_SLEEP_PIN, GPIO_PIN_RESET);
	HAL_Delay(DRV8874_SLEEP_DELAY_MS);	// Wait for the DRV8874 to go to sleep
	if(!DRV8874_pwmInitialized) {
		PWM_init(DRV8874_PWM_TIMER, DRV8874_PWM_FREQUENCY_HZ);
		PWM_initChannel(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL);
		PWM_initChannel(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL);
		PWM_initChannel(DRV8874_PWM_TIMER, DRV8874_VREF_CHANNEL);
		DRV8874_pwmInitialized = true;
	}

	// Initialize the driver run-time state
	// Initialize Run-Time state to all 0's
	dev->isAwake		= false;
	dev->isCoasting		= false;
	dev->vrefSettle_ms	= 0;
	dev->controlMode	= DRV8874_CONTROL_COUNT;
	dev->pwmOffMode		= pwmOffMode;			// Set the PWM OFF mode as requested
	dev->initialized	= true;

	// Compute the settling time of the VREF (setting time is defined because the PWM generated for 
	// VREF is filtered via an RC filter)
	// tau(ms) = R(ohm) * C(nF) / 1,000,000
	const uint64_t rc_ns = (uint64_t)DRV8874_VREF_FILTER_R_OHM * DRV8874_VREF_FILTER_C_NF;
	const uint64_t settleTime_ms = (uint64_t)DRV8874_VREF_SETTLE_TAU_COUNT * rc_ns;		
	dev->vrefSettle_ms = (uint32_t) ((settleTime_ms + 999999) / 1000000);				// ceil (settleTime_ms / 1000000)

	// Set the controlMode of the DRVC8874
	// The IN1 and IN2 control pins are set to control the motor in the most neutral way possibile 
	// ("Coast" if possibile, if not "Brake")
	DRV8874_setControlMode(dev, controlMode);	// Set the control mode as requested
	
	// Set the requested current threshold, with the motor still disabled
	DRV8874_setCurrentLimit_mA(dev, currentLimit_mA);

	// PWM channels stay inactive until wake starts them

	// Capture an the startup value of FAULT, Interrupts handles subsequent changes
	// Lock the Interrupts in order to make sure to read the stable state of the fault pin
	const uint32_t interruptMask = __get_PRIMASK();
	__disable_irq();
	DRV8874_faultActive = HAL_GPIO_ReadPin(DRV8874_FAULT_PORT, DRV8874_FAULT_PIN) == GPIO_PIN_RESET;
	__set_PRIMASK(interruptMask);
}

void DRV8874_close(DRV8874_Object* dev) {
	// Put the DRV8874 to sleep, basically its safe state
	DRV8874_sleep(dev);

	// Reset the RunTime state of the Driver!
	dev->controlMode	= DRV8874_CONTROL_PH_EN;
	dev->pwmOffMode		= DRV8874_PWM_OFF_COAST;
	dev->initialized	= false;
	dev->isAwake		= false;
	dev->isCoasting		= false;
	dev->vrefSettle_ms	= 0;
}

void DRV8874_sleep(DRV8874_Object* dev) {
	DRV8874_checkInitialized(dev);
	
	// Set the Sleep Pin to Sleep Mode and wait the datasheet required delay
	HAL_GPIO_WritePin(DRV8874_SLEEP_PORT, DRV8874_SLEEP_PIN, GPIO_PIN_RESET);
	HAL_Delay(DRV8874_SLEEP_DELAY_MS);

	// PWM_stop keeps the saved duties and stops the counter after the last channel
	if(dev->isAwake) {
		PWM_stop(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL);
		PWM_stop(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL);
		PWM_stop(DRV8874_PWM_TIMER, DRV8874_VREF_CHANNEL);
	}
	dev->isAwake = false;
}

void DRV8874_wake(DRV8874_Object* dev) {
	DRV8874_checkInitialized(dev);
	if(dev->isAwake) {
		return;
	}

	// Load the saved duties and start the three channels while the bridge is disabled
	PWM_start(DRV8874_PWM_TIMER, DRV8874_VREF_CHANNEL);
	PWM_start(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL);
	PWM_start(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL);

	// Let the RC filter settle before enabling the H-bridge (because the RC is controlled
	// by the Timer, which is just been turned on)
	if(dev->vrefSettle_ms != 0) {
		HAL_Delay(dev->vrefSettle_ms);
	}

	// Wake up the DRV8874 and wait for the required delay
	HAL_GPIO_WritePin(DRV8874_SLEEP_PORT, DRV8874_SLEEP_PIN, GPIO_PIN_SET);
	HAL_Delay(DRV8874_WAKE_DELAY_MS);
	dev->isAwake = true;
}

void DRV8874_setControlMode(DRV8874_Object* dev, DRV8874_ControlMode mode) {
	DRV8874_checkInitialized(dev);
	if(mode >= DRV8874_CONTROL_COUNT) {
		Error_Handler();
	}

	if(mode == dev->controlMode) {
		return;
	}

	// If the DRV8874 was NOT sleeping, put it to sleep, modify the control mode, and
	// then wake it up again (the Control Mode input is sampled ONLY at wake up time!)
	const bool wasAwake = dev->isAwake;
	if(wasAwake) {
		DRV8874_sleep(dev);
	}

	switch (mode) {
		case DRV8874_CONTROL_PH_EN:
			HAL_GPIO_WritePin	(DRV8874_PMODE_PORT, DRV8874_PMODE_PIN, GPIO_PIN_RESET);
			break;

		case DRV8874_CONTROL_IN_IN:
			HAL_GPIO_WritePin	(DRV8874_PMODE_PORT, DRV8874_PMODE_PIN, GPIO_PIN_SET);
			break;

		default:
			Error_Handler();
			break;
	}
	dev->controlMode = mode;

	// Set the behaviour of the DRV8874 after wake up (start with the most neutral state,
	// brake in PH/EN mode and Coast in PWM mode)
	if(dev->controlMode == DRV8874_CONTROL_PH_EN) {
		DRV8874_brake(dev);
	}
	else {
		DRV8874_coast(dev);
	}

	// Wake up the DRV8874 if it was awake before the Mode change
	if(wasAwake) {
		DRV8874_wake(dev);
	}
}


void DRV8874_setDutyCycle(DRV8874_Object* dev, int16_t dutyPermille) {
	DRV8874_checkInitialized(dev);
	if (	dutyPermille < -PWM_MAX_DUTY_PERMILLE	||	// Duty must not exceed full reverse
			dutyPermille > PWM_MAX_DUTY_PERMILLE		||	// Duty must not exceed full forward
			!dev->isAwake) {			// Driver must be awake
		Error_Handler();
	}
	
	uint16_t duty_permille_abs;
	if(dutyPermille < 0) {
		duty_permille_abs = (uint16_t)(-dutyPermille);
	}
	else {
		duty_permille_abs = (uint16_t)dutyPermille;
	}
	const bool isForward		= dutyPermille >= 0;

	// Now apply the new Duty Cycle to the H-Bridge. PWM must be applied to IN1 or IN2 based on the Control
	// Mode I'm in, and on the direction requested for the motor (Forward or Reverse)
	
	// PWM_setDuty applies preload at the next update; keep the two writes adjacent
	switch (dev->controlMode) {
		case DRV8874_CONTROL_PH_EN:
			if(isForward) {
				// Set always PH = HIGH	--> Motor forward
				PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, PWM_MAX_DUTY_PERMILLE);
			}
			else {
				// Set always PH = LOW	--> Motor Reverse
				PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, 0);
			}
			// Set the PWM Duty Cycle to EN pin (basically the Motor is controlled in Brake/Forward or
			// Brake/Reverse PWM regime)
			PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, duty_permille_abs);
			break;

		case DRV8874_CONTROL_IN_IN:
			if(dev->pwmOffMode == DRV8874_PWM_OFF_COAST) {
				if(isForward) {
					// To move forward, with Coast PWM --> IN2 = LOW, IN1 = PWM
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, 0);
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, duty_permille_abs);
				}
				else {
					// To move reverse, with Coast PWM --> IN1 = LOW, IN2 = PWM
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, 0);
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, duty_permille_abs);
				}
			}
			else {
				// In the case of Brake when PWM Off, when PWM = HIGH the motor is braking, which is the opposite 
				// of the PWM control I expect
				// Compute 100% − duty richiesto to get the correct Duty Cycle to apply to PWM
				const uint32_t inverse = PWM_MAX_DUTY_PERMILLE - duty_permille_abs;
				
				if(isForward) {
					// To move forward, with Brake PWM --> IN1 = HIGH, IN2 = PWM
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, PWM_MAX_DUTY_PERMILLE);
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, inverse);
				}
				else {
					// To move reverse, with Brake PWM --> IN1 = LOW, IN2 = HIGH
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, PWM_MAX_DUTY_PERMILLE);
					PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, inverse);
				}
			}
			break;

		default:
			Error_Handler();
			break;
	}

	dev->isCoasting = false;
	if (	dev->controlMode == DRV8874_CONTROL_IN_IN	&&	// Coast is available in IN/IN
			dev->pwmOffMode == DRV8874_PWM_OFF_COAST	&&	// Both inputs are LOW during OFF
			dutyPermille == 0) {							// Zero duty commands only OFF
		dev->isCoasting = true;
	}
}

void DRV8874_forward(DRV8874_Object* dev) {
	DRV8874_setDutyCycle(dev, PWM_MAX_DUTY_PERMILLE);
}

void DRV8874_reverse(DRV8874_Object* dev) {
	DRV8874_setDutyCycle(dev, -PWM_MAX_DUTY_PERMILLE);
}

void DRV8874_brake(DRV8874_Object* dev) {
	DRV8874_checkInitialized(dev);


	if(dev->controlMode == DRV8874_CONTROL_PH_EN) {
		PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, 0);
	}
	else {
		PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, PWM_MAX_DUTY_PERMILLE);
		PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, PWM_MAX_DUTY_PERMILLE);
	}

	dev->isCoasting = false;
}


void DRV8874_coast(DRV8874_Object* dev) {
	DRV8874_checkInitialized(dev);
	
	// Coast is only possible in the PWM Control Mode (IN1/IN2)
	if(dev->controlMode != DRV8874_CONTROL_IN_IN) {
		Error_Handler();
	}

	
	// Coast in PWM Mode --> IN1 = 0, IN2 = 0
	PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, 0);
	PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, 0);
	
	dev->isCoasting = true;
}


bool DRV8874_readCurrent_mA(DRV8874_Object* dev, uint32_t* current_mA) {
	DRV8874_checkInitialized(dev);
	if (	current_mA == NULL					||	// Output pointer must be valid
			DRV8874_IPROPI_RESISTOR_OHM == 0	||	// Current sensing needs the resistor
			!dev->isAwake) {						// Driver must be awake
		Error_Handler();
	}
	if(dev->isCoasting) {
		return false;
	}

	ADC_Sample sample;
	if(!ADC_readOnce(&DRV8874_IPROPI_ADC, DRV8874_IPROPI_ADC_CHANNEL, &sample)) {
		DRV8874_sleep(dev);
		Error_Handler();
	}
	// I(A) = V(V) / (R(ohm) * AIPROPI(A/A)). Return nonnegative current in mA
	// This is an estimate, affected by mirror accuracy and possible VREF clamping
	const uint64_t ratio = (uint64_t)DRV8874_IPROPI_RESISTOR_OHM * DRV8874_AIPROPI_TYP_UA_PER_A;
	const uint64_t current = ((uint64_t)sample.voltage_mV * 1000000 + ratio / 2) / ratio;
	if(current > UINT32_MAX) {
		DRV8874_sleep(dev);
		Error_Handler();
	}
	*current_mA = (uint32_t)current;
	return true;
}

void DRV8874_setCurrentLimit_mA(DRV8874_Object* dev, uint32_t limit_mA) {
	DRV8874_checkInitialized(dev);
	if (	limit_mA == 0						||	// Current limit must be positive
			DRV8874_IPROPI_RESISTOR_OHM == 0	||	// Current regulation needs the resistor
			DRV8874_VREF_FULL_SCALE_MV == 0) {		// VREF full scale must be positive
		Error_Handler();
	}

	// VREF(mV) = ITRIP(mA) * R(ohm) * AIPROPI(uA/A) / 1,000,000
	const uint64_t ratio = (uint64_t)DRV8874_IPROPI_RESISTOR_OHM * DRV8874_AIPROPI_TYP_UA_PER_A;
	const uint64_t maximum = (uint64_t)DRV8874_VREF_FULL_SCALE_MV * 1000000;
	
	// Check the bound before multiplying, including for oversized current requests
	uint64_t voltageScaled;
	if(limit_mA > maximum / ratio) {
		voltageScaled = maximum;
	}
	else {
		voltageScaled = (uint64_t)limit_mA * ratio;
	}
	if(voltageScaled < 500000) {
		Error_Handler();
	}
	const uint32_t voltage_mV = (uint32_t)((voltageScaled + 500000) / 1000000);
	const uint32_t duty_permille = (uint32_t)(((uint64_t)voltage_mV * PWM_MAX_DUTY_PERMILLE +
		DRV8874_VREF_FULL_SCALE_MV / 2) / DRV8874_VREF_FULL_SCALE_MV);
	// Do not silently replace a nonzero current limit with zero VREF
	if(duty_permille == 0) {
		Error_Handler();
	}
	PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_VREF_CHANNEL, duty_permille);
}


// Called from the application's HAL_GPIO_EXTI_Callback; other EXTI pins are ignored
void DRV8874_faultIRQHandler(uint16_t GPIO_Pin) {
	if(GPIO_Pin == DRV8874_FAULT_PIN) {
		DRV8874_faultActive = HAL_GPIO_ReadPin(DRV8874_FAULT_PORT,
			DRV8874_FAULT_PIN) == GPIO_PIN_RESET;	// nFAULT is asserted LOW
	}
}

bool DRV8874_isFaultActive(DRV8874_Object* dev) {
	DRV8874_checkInitialized(dev);
	return DRV8874_faultActive;
}

void DRV8874_resetFault(DRV8874_Object* dev) {
	DRV8874_checkInitialized(dev);
	
	// Fault can be manually resetted ONLY IF the DRV8874 mode is Latching the fault
	// In other case DRV8874 automatically re-tries to reset fault autonusly
	if (	(DRV8874_CURRENT_MODE != DRV8874_IMODE_FIXED_LATCH)	&&	// Fixed latch permits manual recovery
			(DRV8874_CURRENT_MODE != DRV8874_IMODE_CBC_LATCH)) {	// CBC latch permits manual recovery
		Error_Handler();
	}

	//
	DRV8874_sleep(dev);

	// Recovery does not automatically resume the previous motor command
	PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN1_EN_CHANNEL, 0);
	PWM_setDuty(DRV8874_PWM_TIMER, DRV8874_IN2_PH_CHANNEL, 0);
	dev->isCoasting = (dev->controlMode == DRV8874_CONTROL_IN_IN);
	DRV8874_wake(dev);
}
