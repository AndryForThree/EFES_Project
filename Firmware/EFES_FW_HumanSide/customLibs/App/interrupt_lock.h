#ifndef EFES_INTERRUPT_LOCK_H_
#define EFES_INTERRUPT_LOCK_H_

#include <stdint.h>

uint32_t lock(void);
void unlock(uint32_t mask);

#endif
