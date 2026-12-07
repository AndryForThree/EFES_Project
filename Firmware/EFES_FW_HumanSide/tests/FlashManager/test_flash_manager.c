#include "FlashManager.h"
#include "W25Q32_flash.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t flash_data[W25Q32_FLASH_SIZE_BYTES];
static size_t flash_length;
static bool driver_initialized;
static bool complete_on_poll;
static unsigned read_count;
static bool driver_busy;
static bool driver_refuse;
static uint32_t driver_address;
static void* driver_buffer;
static size_t driver_length;

_Noreturn void Error_Handler(void) {
	exit(42);
}

void W25Q32_init(void) {
	assert(!driver_initialized);
	driver_initialized = true;
}

bool W25Q32_read(uint32_t address, void* buffer, size_t length_bytes) {
	assert(driver_initialized);
	if (driver_busy || driver_refuse) {
		return false;
	}
	assert(address <= flash_length && length_bytes <= flash_length - address);
	read_count++;
	driver_address = address;
	driver_buffer = buffer;
	driver_length = length_bytes;
	driver_busy = true;
	return true;
}

static void complete_transfer(void) {
	assert(driver_busy);
	memcpy(driver_buffer, flash_data + driver_address, driver_length);
	driver_busy = false;
}

bool W25Q32_transfer_busy(void) {
	if (complete_on_poll && driver_busy) {
		complete_transfer();
	}
	return driver_busy;
}

static void load_catalog(void) {
	complete_on_poll = true;
	FlashManager_init();
	complete_on_poll = false;
	assert(!driver_busy);
}

static void test_read(void) {
	load_catalog();
	assert(read_count == 2);
	assert(driver_address == 4 && driver_length == 3 * 20);

	uint8_t first[3] = {0};
	uint8_t second[4] = {0};
	bool first_ready = false;
	bool second_ready = false;
	assert(FlashManager_read(FLASH_ASSET_TEST_2, 1, first, sizeof(first), &first_ready));
	assert(!FlashManager_read(FLASH_ASSET_TEST_3, 0, second, sizeof(second), &second_ready));
	assert(!first_ready && !second_ready && !driver_busy);
	driver_refuse = true;
	FlashManager_process();
	assert(!first_ready && !driver_busy);
	driver_refuse = false;
	FlashManager_process();
	assert(driver_busy && driver_buffer == first && !first_ready);
	FlashManager_process();
	assert(!first_ready);
	complete_transfer();
	assert(!first_ready);
	FlashManager_process();
	assert(first_ready && !second_ready);
	assert(memcmp(first, "\x00\x07\xe0", sizeof(first)) == 0);

	assert(FlashManager_read(FLASH_ASSET_TEST_3, 0, second, sizeof(second), &second_ready));
	FlashManager_process();
	assert(first_ready && !second_ready && driver_buffer == second);
	complete_transfer();
	FlashManager_process();
	assert(first_ready && second_ready);
	assert(memcmp(second, "\x00\x80\x00\x00", sizeof(second)) == 0);
}

int main(int argc, char** argv) {
	assert(argc == 3);
	FILE* input = fopen(argv[2], "rb");
	assert(input != NULL);
	flash_length = fread(flash_data, 1, sizeof(flash_data), input);
	assert(!ferror(input));
	fclose(input);
	uint8_t buffer[8];
	bool ready = false;
	const char* scenario = argv[1];
	if (strcmp(scenario, "read") == 0) {
		test_read();
		return 0;
	}
	if (strcmp(scenario, "before_init") == 0) {
		FlashManager_process();

	} else if (strcmp(scenario, "read_before_init") == 0) {
		FlashManager_read(FLASH_ASSET_TEST_2, 0, buffer, 1, &ready);
	} else {
		load_catalog();
		if (strcmp(scenario, "catalog") == 0) {
			return 0;
		} else if (strcmp(scenario, "last_entry") == 0) {
			assert(FlashManager_read((FlashAssetId)FLASH_MANAGER_MAX_ASSETS, 0, buffer, 2, &ready));
			FlashManager_process();
			assert(driver_address == 4 + 20 * FLASH_MANAGER_MAX_ASSETS + 2 * (FLASH_MANAGER_MAX_ASSETS - 1));
			complete_transfer();
			FlashManager_process();
			assert(ready && buffer[0] == 0 && buffer[1] == 0);
			return 0;
		} else if (strcmp(scenario, "last_id") == 0) {
			assert(FlashManager_read((FlashAssetId)256, 0, buffer, 2, &ready));
			FlashManager_process();
			complete_transfer();
			FlashManager_process();
			assert(ready && buffer[0] == 0 && buffer[1] == 0x80);
			return 0;
		} else if (strcmp(scenario, "init_twice") == 0) {
			FlashManager_init();
		} else if (strcmp(scenario, "missing") == 0) {
			FlashManager_read((FlashAssetId)250, 0, buffer, 1, &ready);
		} else if (strcmp(scenario, "invalid_id") == 0) {
			FlashManager_read(FLASH_ASSET_INVALID, 0, buffer, 1, &ready);
		} else if (strcmp(scenario, "null_buffer") == 0) {
			FlashManager_read(FLASH_ASSET_TEST_2, 0, NULL, 1, &ready);
		} else if (strcmp(scenario, "null_ready") == 0) {
			FlashManager_read(FLASH_ASSET_TEST_2, 0, buffer, 1, NULL);
		} else if (strcmp(scenario, "zero_length") == 0) {
			FlashManager_read(FLASH_ASSET_TEST_2, 0, buffer, 0, &ready);
		} else if (strcmp(scenario, "range") == 0) {
			FlashManager_read(FLASH_ASSET_TEST_2, 5, buffer, 2, &ready);
		} else if (strcmp(scenario, "overflow") == 0) {
			FlashManager_read(FLASH_ASSET_TEST_2, UINT32_MAX, buffer, 1, &ready);
		} else if (strcmp(scenario, "consumer_owns_buffer") == 0) {
			ready = true;
			FlashManager_read(FLASH_ASSET_TEST_2, 0, buffer, 1, &ready);
		}
	}
	assert(!"Expected Error_Handler");
	return 1;
}
