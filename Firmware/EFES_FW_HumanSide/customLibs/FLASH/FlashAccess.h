#ifndef FLASHACCESS_H
#define FLASHACCESS_H

typedef enum {
	FLASH_OPERATION_IDLE,
	FLASH_OPERATION_ASSET_READ,
	FLASH_OPERATION_RING_READ,
	FLASH_OPERATION_RING_SAVE
} FlashOperation;

// Shared by managers running in the main loop, each operation owns flash until completion
extern FlashOperation flash_operation;

#endif
