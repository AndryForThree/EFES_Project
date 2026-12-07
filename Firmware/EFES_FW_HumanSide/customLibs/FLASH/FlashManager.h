#ifndef FLASH_MANAGER_H
#define FLASH_MANAGER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "flash_assets_generated.h"

#define FLASH_MANAGER_MAX_ASSETS 32

// Call once after hardware setup with DMA and tick interrupts enabled
// Initializes the W25Q32 and loads the catalog before returning
void FlashManager_init(void);
void FlashManager_process(void);

bool FlashManager_read(FlashAssetId id, uint32_t offset, void* buffer, size_t length, bool* ready);

#endif
