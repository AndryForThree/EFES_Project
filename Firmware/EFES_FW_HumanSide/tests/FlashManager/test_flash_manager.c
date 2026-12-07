#include "FlashManager.h"
#include "W25Q32_flash.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t flash_data[W25Q32_FLASH_SIZE_BYTES];
static bool driver_initialized;
static bool complete_on_poll;
static unsigned read_count;
static bool driver_busy;
static bool driver_refuse;
static uint32_t driver_address;
static void* driver_buffer;
static const void* program_buffer;
static size_t driver_length;
static unsigned chip_busy_polls;
static unsigned program_count;
static unsigned erase_count;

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
	if (chip_busy_polls != 0) {
		chip_busy_polls--;
		return false;
	}
	assert(address <= sizeof(flash_data) && length_bytes <= sizeof(flash_data) - address);
	if (address < FLASH_ASSET_LIMIT_BYTES) {
		read_count++;
	}
	driver_address = address;
	driver_buffer = buffer;
	driver_length = length_bytes;
	driver_busy = true;
	return true;
}

static void complete_transfer(void) {
	assert(driver_busy);
	if (program_buffer != NULL) {
		const uint8_t* source = program_buffer;
		for (size_t i = 0; i < driver_length; i++) {
			assert((flash_data[driver_address + i] & source[i]) == source[i]);
			flash_data[driver_address + i] &= source[i];
		}
		program_buffer = NULL;
		chip_busy_polls = 2;
	} else {
		memcpy(driver_buffer, flash_data + driver_address, driver_length);
	}
	driver_busy = false;
}

bool W25Q32_program(uint32_t address, const void* buffer, size_t length_bytes) {
	if (driver_busy || driver_refuse) {
		return false;
	}
	if (chip_busy_polls != 0) {
		chip_busy_polls--;
		return false;
	}
	assert(address >= FLASH_ASSET_LIMIT_BYTES && address < sizeof(flash_data));
	assert(length_bytes <= W25Q32_PAGE_BYTES - address % W25Q32_PAGE_BYTES);
	program_count++;
	driver_address = address;
	program_buffer = buffer;
	driver_length = length_bytes;
	driver_busy = true;
	return true;
}

bool W25Q32_erase(W25Q32_erase_type_t type, uint32_t address) {
	assert(type == W25Q32_ERASE_SECTOR);
	assert(address >= FLASH_ASSET_LIMIT_BYTES && address < sizeof(flash_data));
	assert(address % W25Q32_FLASH_SECTOR_BYTES == 0);
	if (driver_busy || driver_refuse) {
		return false;
	}
	if (chip_busy_polls != 0) {
		chip_busy_polls--;
		return false;
	}
	erase_count++;
	memset(flash_data + address, 0xff, W25Q32_FLASH_SECTOR_BYTES);
	chip_busy_polls = 2;
	return true;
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

static void finish_save(bool* ready) {
	for (unsigned i = 0; i < 100 && !*ready; i++) {
		FlashManager_process();
		if (driver_busy) {
			complete_transfer();
			assert(!*ready);
		}
	}
	assert(*ready);
}

static void setup_ring(size_t block_bytes, size_t total_bytes) {
	complete_on_poll = true;
	FlashManager_ringSetup(block_bytes, total_bytes);
	complete_on_poll = false;
}

static bool load_ring(void* buffer) {
	complete_on_poll = true;
	bool found = FlashManager_ringLoad(buffer);
	complete_on_poll = false;
	return found;
}

static void test_ring_rotation(size_t total_bytes) {
	load_catalog();
	uint32_t value = 0;
	bool ready = false;
	setup_ring(sizeof(value), total_bytes);
	assert(!load_ring(&value));
	assert(FlashManager_ringSave(&value, &ready));
	assert(!ready);
	value = UINT32_MAX;
	bool other_ready = false;
	assert(!FlashManager_ringSave(&value, &other_ready));
	uint8_t asset = 0;
	assert(!FlashManager_read(FLASH_ASSET_TEST_2, 0, &asset, sizeof(asset), &other_ready));
	finish_save(&ready);
	assert(load_ring(&value) && value == 0);
	assert(driver_address == FLASH_ASSET_LIMIT_BYTES && driver_length == 20);
	ready = false;
	assert(FlashManager_ringSave(&value, &ready));
	finish_save(&ready);
	assert(program_count == 1 && erase_count == 0);

	if (total_bytes == FLASH_MANAGER_RING_ALL_BYTES) {
		total_bytes = W25Q32_FLASH_SIZE_BYTES - FLASH_ASSET_LIMIT_BYTES;
	}
	const uint32_t slots_per_page = W25Q32_PAGE_BYTES / 20;
	const uint32_t slots = total_bytes / W25Q32_PAGE_BYTES * slots_per_page;
	for (uint32_t i = 1; i < slots; i++) {
		ready = false;
		assert(FlashManager_ringSave(&i, &ready));
		finish_save(&ready);
	}
	assert(erase_count == 0 && program_count == slots);
	assert(driver_address == FLASH_ASSET_LIMIT_BYTES + total_bytes - W25Q32_PAGE_BYTES + (slots_per_page - 1) * 20);
	value = slots;
	ready = false;
	assert(FlashManager_ringSave(&value, &ready));
	finish_save(&ready);
	assert(erase_count == 1 && program_count == slots + 1);
	assert(driver_address == FLASH_ASSET_LIMIT_BYTES);
}

static void test_ring_recovery(void) {
	load_catalog();
	uint32_t value = 0;
	setup_ring(sizeof(value), FLASH_MANAGER_RING_ALL_BYTES);
	assert(load_ring(&value) && value == 42);
	value = 43;
	bool ready = false;
	assert(FlashManager_ringSave(&value, &ready));
	finish_save(&ready);
	assert(erase_count == 0 && program_count == 1);
	assert(driver_address == FLASH_ASSET_LIMIT_BYTES + 2 * 20);
	flash_data[driver_address] = 0;
	assert(!load_ring(&value));
}

static void test_read(void) {
	load_catalog();
	assert(read_count == 2);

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
	memset(flash_data, 0xff, sizeof(flash_data));
	assert(fread(flash_data, 1, sizeof(flash_data), input) >= FLASH_CATALOG_COUNT_BYTES);
	assert(!ferror(input));
	fclose(input);
	uint8_t buffer[8];
	bool ready = false;
	const char* scenario = argv[1];
	if (strcmp(scenario, "ring_rotation") == 0) {
		test_ring_rotation(FLASH_MANAGER_RING_ALL_BYTES);
		return 0;
	}
	if (strcmp(scenario, "ring_two_sectors") == 0) {
		test_ring_rotation(2 * W25Q32_FLASH_SECTOR_BYTES);
		return 0;
	}
	if (strcmp(scenario, "ring_recovery") == 0) {
		test_ring_recovery();
		return 0;
	}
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
