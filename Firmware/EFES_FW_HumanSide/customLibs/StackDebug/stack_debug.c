#include "stm32g4xx.h"

#define STACK_WATERMARK_PATTERN 0xA57AC3E9

extern uint8_t _stack_guard_start;
extern uint32_t _sstack;
extern uint32_t _estack;

// Set up the main stack before SystemInit and the C runtime initialization
void StackDebug_Init(void) {
	const uintptr_t guard_start = (uintptr_t)&_stack_guard_start;
	const uintptr_t stack_start = (uintptr_t)&_sstack;
	const uintptr_t active_stack = __get_MSP();
	const uint32_t guard_size = stack_start - guard_start;
	const uint32_t guard_size_log2 = 31 - __CLZ(guard_size);

	for (uintptr_t address = stack_start; address < active_stack; address += sizeof(uint32_t)) {
		*(volatile uint32_t*)address = STACK_WATERMARK_PATTERN;
	}

	// Unmapped addresses keep the default permissions for privileged code
	MPU->RNR = 0;
	MPU->RBAR = guard_start;
	MPU->RASR = MPU_RASR_XN_Msk |
		((guard_size_log2 - 1) << MPU_RASR_SIZE_Pos) |
		MPU_RASR_ENABLE_Msk;
	SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA_Msk;
	MPU->CTRL = MPU_CTRL_PRIVDEFENA_Msk | MPU_CTRL_ENABLE_Msk;
	__DSB();
	__ISB();
}

// Read the maximum observed main stack usage in bytes from the debugger
uint32_t StackDebug_GetPeakBytes(void) {
	uintptr_t address = (uintptr_t)&_sstack;
	const uintptr_t stack_end = (uintptr_t)&_estack;

	while (address < stack_end &&
		*(const volatile uint32_t*)address == STACK_WATERMARK_PATTERN) {
		address += sizeof(uint32_t);
	}

	return stack_end - address;
}
