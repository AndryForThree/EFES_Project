#ifndef FLASHASSETMANAGER_H
#define FLASHASSETMANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flash_assets_generated.h"

#define FLASH_MANAGER_MAX_ASSETS 32

// Call once after hardware and W25Q32 setup with DMA and tick interrupts enabled
// Loads the asset catalog before returning
void FlashAssetManager_init				(void);
void FlashAssetManager_process			(void);
bool FlashAssetManager_read				(FlashAssetId id, uint32_t offset, void* buffer, size_t length, bool* ready);
uint32_t FlashAssetManager_assetsEnd(void);

#endif
