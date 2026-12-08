#ifndef FLASHRINGMANAGER_H
#define FLASHRINGMANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FLASH_MANAGER_RING_ALL_BLOCKS 0

void FlashRingManager_setup			(uint32_t assets_end, size_t block_bytes, size_t total_blocks);
// Returns false while busy and leaves both flags untouched
// On true, found indicates whether a read was queued, wait for ready only if found is true
bool FlashRingManager_load			(void* buffer, bool* ready, bool* found);
bool FlashRingManager_save			(const void* buffer, bool* ready);
void FlashRingManager_process(void);

#endif
