#ifndef FLASH_MANAGER_H
#define FLASH_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flash_assets_generated.h"

#define FLASH_MANAGER_MAX_ASSETS 32
#define FLASH_MANAGER_RING_ALL_BYTES 0

// Call once after hardware setup with DMA and tick interrupts enabled
// Initializes the W25Q32 and loads the asset catalog before returning
void FlashManager_init(void);
void FlashManager_process(void);
bool FlashManager_readNeedsProcess(void);

bool FlashManager_read			(FlashAssetId id, uint32_t offset, void* buffer, size_t length, bool* ready);

void FlashManager_ringSetup(size_t block_bytes, size_t total_bytes);
bool FlashManager_ringLoad(void* buffer);
bool FlashManager_ringSave(const void* buffer, bool* ready);

#endif
