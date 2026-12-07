#include "FlashManager.h"
#include "W25Q32_flash.h"
#include "main.h"

#include <string.h>

#define RING_START_ADDRESS FLASH_ASSET_LIMIT_BYTES
#define RING_RECORD_MAGIC 0x31474E52
#define RING_CRC_POLYNOMIAL 0xEDB88320
#define RING_SEQUENCE_HALF_RANGE 0x80000000

_Noreturn void Error_Handler(void);

// Match the 20-byte little-endian catalog entry read directly by DMA
typedef struct {
	FlashAssetId		id;			// ID of the asset
	uint32_t			offset;		// Address offset (from the start of the package) of the Asset
	uint32_t			length;		// Number of bytes of the Asset
	uint16_t			width;		// For Image asset only: Width (in pixel) of image
	uint16_t			height;		// For Image asset only: Length (in pixel) of image
	FlashAssetFormat 	format;		// Format of the Asset
} FlashAsset;

typedef struct {
	uint32_t		count;	// Number of assets in the catalog (defined in the catalog intro!)
	FlashAsset 		assets[FLASH_MANAGER_MAX_ASSETS];
} FlashCatalog;

typedef enum {
	FLASH_OPERATION_IDLE,
	FLASH_OPERATION_READ,
	FLASH_OPERATION_RING_SAVE
} FlashOperation;

typedef struct {
	uint32_t magic;
	uint32_t crc;
	uint32_t sequence;
	uint32_t length_bytes;
} RingRecordHeader;

typedef struct {
	RingRecordHeader header;
	uint8_t payload[W25Q32_PAGE_BYTES - sizeof(RingRecordHeader)];
} RingRecord;

typedef enum {
	RING_CHECK_LATEST,
	RING_FIND_SLOT,
	RING_ERASE_SECTOR,
	RING_PROGRAM,
	RING_VERIFY
} RingStep;

typedef struct {
	bool		initialized;		// Ring setup is complete
	size_t		block_bytes;		// Number of bytes per block in the Ring
	uint32_t	end_address;		// Last 
	uint32_t	latest_address;		// Is there a valid record (zero if empty)
	uint32_t	latest_sequence;	// 
	uint32_t	write_address;		// 
	RingStep	step;				// 
	bool*		ready;				// 
	RingRecord	pending;			// 
	RingRecord	readback;			// 
} FlashRing;

_Static_assert(sizeof(RingRecord) == W25Q32_PAGE_BYTES, "A ring record must fit within a page");
_Static_assert(W25Q32_FLASH_SECTOR_BYTES % W25Q32_PAGE_BYTES == 0, "Flash pages must fit within a sector");
_Static_assert(RING_START_ADDRESS >= FLASH_CATALOG_COUNT_BYTES &&
			   RING_START_ADDRESS % W25Q32_FLASH_SECTOR_BYTES == 0 &&
			   RING_START_ADDRESS <= W25Q32_FLASH_SIZE_BYTES - 2 * W25Q32_FLASH_SECTOR_BYTES,
			   "The ring needs at least two aligned sectors");

// General state of the Library
static bool				initialized;		// Is the FlashManager library initialized?
static FlashOperation	operation;			// Current Flash Manager operation
static bool				transfer_started;	// Is the operation actually started on physical Flash (SPI is communicating?)?
	
// Asset Manager state
static FlashCatalog catalog;								// Asset catalog downloaded from the Flash
				
// Read request state
static uint32_t		read_address;	// Start address of the read in Flash
static void*		read_buffer;	// Caller's buffer where the data is written
static size_t		read_length;	// Number of bytes to read
static bool*		read_ready;		// Caller's flag set to true when the read completes

static FlashRing ring;





// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

// One call starts the transfer, later calls observe its completion
static bool read_bytes(uint32_t address, void* buffer, size_t length) {
	// If the transfer did not already start, start it
	if (!transfer_started) {
		transfer_started = W25Q32_read(address, buffer, length);
		return false;
	}

	// If the transfer started already, check if finshed
	if (W25Q32_transfer_busy()) {
		return false;
	}

	// Indicate the transfer finished
	transfer_started = false;
	return true;
}

static const FlashAsset* find_asset(FlashAssetId id) {
	if (	!initialized				||	// The catalog must be loaded
			id <= FLASH_ASSET_INVALID) {	// The requested ID must be positive
		Error_Handler();
	}
	for (uint32_t i = 0; i < catalog.count; i++) {
		if (catalog.assets[i].id == id) {
			return &catalog.assets[i];
		}
	}
	Error_Handler();
}

static void check_catalog(void) {
	// The minimu offset for the first asset, must be the dimension of the catalog! (so the asset does not overlap with catalog)
	uint32_t min_offset			= FLASH_CATALOG_COUNT_BYTES + catalog.count * FLASH_CATALOG_ENTRY_BYTES;
	FlashAssetId previous_id	= FLASH_ASSET_INVALID;	// Set the previous ID to the invalid one, so I can check if the IDs are growing
	
	// Loop through all the catalog entries
	for (uint32_t i = 0; i < catalog.count; i++) {
		const FlashAsset* asset = &catalog.assets[i];
		uint64_t end_offset = (uint64_t)asset->offset + asset->length;
		if (	asset->id <= previous_id								||	// IDs must be nonzero and strictly increasing
				asset->offset < min_offset								||	// Data must not overlap the catalog or previous asset
				asset->length == 0										||	// Each asset must contain data
				end_offset > RING_START_ADDRESS) {						// All asset data must fit in Flash
			Error_Handler();
		}
		
		uint64_t expected_length;
		// Reject unknown formats and check the expected byte count for each image format
		switch (asset->format) {
			case FLASH_FORMAT_PALETTE4_ALPHA4:
				expected_length = (uint64_t)asset->width * asset->height;
				expected_length += 32;
				if (asset->length != expected_length) {
					Error_Handler();
				}
				break;
			case FLASH_FORMAT_RGB565:
				expected_length = (uint64_t)asset->width * asset->height;
				expected_length *= 2;
				if (asset->length != expected_length) {
					Error_Handler();
				}
				break;
			case FLASH_FORMAT_PCM_S16LE_MONO_24000:
				break;
			case FLASH_FORMAT_RGB666:
				expected_length = (uint64_t)asset->width * asset->height * 3;
				if (asset->length != expected_length) {
					Error_Handler();
				}
				break;
			default:
				Error_Handler();
		}

		// Require positive image dimensions and complete 16-bit PCM samples
		switch (asset->format) {
			case FLASH_FORMAT_PALETTE4_ALPHA4:	// Image-Format asset
			case FLASH_FORMAT_RGB565:			// Image-Format asset
			case FLASH_FORMAT_RGB666:			// Image-Format asset
				// Dimensions only apply to images
				if (	asset->width == 0		||	// Image width must be positive
						asset->height == 0) {		// Image height must be positive
					Error_Handler();
				}
				break;
			case FLASH_FORMAT_PCM_S16LE_MONO_24000:
				if (asset->length % 2 != 0) {	// Each PCM sample occupies two bytes
					Error_Handler();
				}
				break;
			default:
				Error_Handler();
				break;	
		}
		
		// Save information about this asset, to check compatibility with next asset
		previous_id	= asset->id;
		min_offset	= (uint32_t)end_offset;
	}
}

static size_t ring_record_bytes(void) {
	return sizeof(RingRecordHeader) + ring.block_bytes;
}

static uint32_t ring_crc(const RingRecord* record) {
	const uint8_t* bytes = (const uint8_t*)record;
	uint32_t crc = UINT32_MAX;
	for (size_t i = offsetof(RingRecordHeader, sequence); i < ring_record_bytes(); i++) {
		crc ^= bytes[i];
		for (unsigned int bit = 0; bit < 8; bit++) {
			uint32_t mask = 0U - (crc & 1);
			crc = (crc >> 1) ^ (RING_CRC_POLYNOMIAL & mask);
		}
	}
	return ~crc;
}

static bool ring_record_valid(const RingRecord* record) {
	return record->header.magic == RING_RECORD_MAGIC &&
		   record->header.length_bytes == ring.block_bytes &&
		   record->header.crc == ring_crc(record);
}

static uint32_t next_ring_address(uint32_t address) {
	size_t record_bytes = ring_record_bytes();
	size_t page_offset = address % W25Q32_PAGE_BYTES;
	if (page_offset + 2 * record_bytes > W25Q32_PAGE_BYTES) {
		address += W25Q32_PAGE_BYTES - page_offset;
	} else {
		address += record_bytes;
	}
	if (address == ring.end_address) {
		address = RING_START_ADDRESS;
	}
	return address;
}

static void scan_ring(void) {
	uint8_t page[W25Q32_PAGE_BYTES];
	size_t record_bytes = ring_record_bytes();
	for (uint32_t address = RING_START_ADDRESS; address < ring.end_address; address += sizeof(page)) {
		while (!W25Q32_read(address, page, sizeof(page))) {}
		while (W25Q32_transfer_busy()) {}

		for (size_t offset = 0; offset + record_bytes <= sizeof(page); offset += record_bytes) {
			memcpy(&ring.readback, page + offset, record_bytes);
			if (ring_record_valid(&ring.readback)) {
				uint32_t sequence = ring.readback.header.sequence;
				uint32_t distance = sequence - ring.latest_sequence;
				if (ring.latest_address == 0 || (distance != 0 && distance < RING_SEQUENCE_HALF_RANGE)) {
					ring.latest_address = address + offset;
					ring.latest_sequence = sequence;
				}
			}
		}
	}

	ring.write_address = RING_START_ADDRESS;
	if (ring.latest_address != 0) {
		ring.write_address = next_ring_address(ring.latest_address);
	}
}

static bool ring_slot_erased(void) {
	const uint8_t* bytes = (const uint8_t*)&ring.readback;
	for (size_t i = 0; i < ring_record_bytes(); i++) {
		if (bytes[i] != UINT8_MAX) {
			return false;
		}
	}
	return true;
}

static void finish_ring_save(void) {
	*ring.ready = true;
	operation = FLASH_OPERATION_IDLE;
}

static void process_ring_save(void) {
	size_t record_bytes = ring_record_bytes();
	switch (ring.step) {
		case RING_CHECK_LATEST:
			if (read_bytes(ring.latest_address, &ring.readback, record_bytes)) {
				if (ring_record_valid(&ring.readback) &&
					memcmp(ring.pending.payload, ring.readback.payload, ring.block_bytes) == 0) {
					finish_ring_save();
				} else {
					ring.step = RING_FIND_SLOT;
				}
			}
			break;

		case RING_FIND_SLOT:
			if (read_bytes(ring.write_address, &ring.readback, record_bytes)) {
				if (ring_slot_erased()) {
					ring.step = RING_PROGRAM;
				} else if (ring.write_address % W25Q32_FLASH_SECTOR_BYTES == 0) {
					// The next sector can be reclaimed while the latest record stays intact
					ring.step = RING_ERASE_SECTOR;
				} else {
					// Skip a slot left by an interrupted write
					ring.write_address = next_ring_address(ring.write_address);
				}
			}
			break;

		case RING_ERASE_SECTOR:
			if (W25Q32_erase(W25Q32_ERASE_SECTOR, ring.write_address)) {
				ring.step = RING_PROGRAM;
			}
			break;

		case RING_PROGRAM:
			if (W25Q32_program(ring.write_address, &ring.pending, record_bytes)) {
				ring.step = RING_VERIFY;
			}
			break;

		case RING_VERIFY:
			// The read is accepted after DMA and the internal page program complete
			if (read_bytes(ring.write_address, &ring.readback, record_bytes)) {
				if (memcmp(&ring.pending, &ring.readback, record_bytes) != 0) {
					Error_Handler();
				}
				ring.latest_address = ring.write_address;
				ring.latest_sequence = ring.pending.header.sequence;
				ring.write_address = next_ring_address(ring.write_address);
				finish_ring_save();
			}
			break;

		default:
			Error_Handler();
	}
}



// =========================================================================
// ----------------------------- PUBLIC FUNCTIONS --------------------------
// =========================================================================


void FlashManager_init(void) {
	if (initialized) {
		Error_Handler();
	}

	// Initialize the Flash 
	W25Q32_init();

	// Read the catalog header!
	// Retry the catalog header read until the flash driver accepts it (SPI might be busy)
	while (!W25Q32_read(0, &catalog.count, sizeof(catalog.count))) {}

	// Wait for the catalog header reading to be finished
	while (W25Q32_transfer_busy()) {}
	
	// Check if the catalog is bigger than the maximum allowed size
	if (catalog.count > FLASH_MANAGER_MAX_ASSETS) {
		Error_Handler();
	}

	// Check if there ara available assets in the flash
	if (catalog.count != 0) {

		// Read all the Catalog entries
		size_t catalog_bytes = catalog.count * sizeof(catalog.assets[0]);
		while (!W25Q32_read(FLASH_CATALOG_COUNT_BYTES, catalog.assets, catalog_bytes)) {}
		while (W25Q32_transfer_busy()) {}
		
		// Check if the downloaded catalog is valid (all fields of all entries
		// must be valid and usable)
		check_catalog();
	}

	// Initialize the FlashManager status
	operation			= FLASH_OPERATION_IDLE;
	transfer_started	= false;
	initialized 		= true;
}

bool FlashManager_readNeedsProcess(void) {
	return operation == FLASH_OPERATION_READ &&
			(!transfer_started || !W25Q32_transfer_busy());
}

void FlashManager_process(void) {
	if (!initialized) {		// FlashManager must be initialized
		Error_Handler();
	}

	// If a request is pending, handle it
	

	switch (operation) {
		case FLASH_OPERATION_IDLE:
			break;

		case FLASH_OPERATION_READ:	// A read request must be pending
			if (read_bytes(read_address, read_buffer, read_length)) {	// The read must finish before the buffer is ready
				// Set the Completion Flag, so the user of this data can know the data
				// are ready
				*read_ready = true;

				// Set the FlashManager as ready to receive new operations
				operation = FLASH_OPERATION_IDLE;
			}
			break;

		case FLASH_OPERATION_RING_SAVE:
			process_ring_save();
			break;

		default:
			Error_Handler();
	}
}

bool FlashManager_read(FlashAssetId id, uint32_t offset, void* buffer, size_t length, bool* ready) {
	
	const FlashAsset* asset = find_asset(id);
	if (	!initialized								||	// Flash manager must be initialized to handle requests
			buffer == NULL								||	// A destination buffer is required
			ready == NULL								||	// A completion flag is required
			*ready == true								||	// Completion flag must be false, so FlashManager set it true when it finishes the read!
			length == 0							||	// The read must request at least one byte
			offset > asset->length				||	// The starting offset must be within the asset
			length > asset->length - offset) {	// The entire read must fit in the asset
		Error_Handler();
	}

	// Check if the FlashManager is already handling other requests, 
	// andin that case reject this request
	if (operation != FLASH_OPERATION_IDLE) {
		return false;
	}

	// Set the Flash manager state to start a Read Operation
	read_address	= asset->offset + offset;	// Save the starting address to be read in Flash
	read_buffer		= buffer;						// Save the target buffer whare to save the bytes read from Flash
	read_length		= length;					// Save how many bytes to read from memory
	read_ready		= ready;						// Save the pointer to the completion flag
	operation		= FLASH_OPERATION_READ;			// Indicate that FlashManager is handling a request
	
	return true;
}

void FlashManager_ringSetup(size_t block_bytes, size_t total_bytes) {
	const size_t available_bytes = W25Q32_FLASH_SIZE_BYTES - RING_START_ADDRESS;
	if (total_bytes == FLASH_MANAGER_RING_ALL_BYTES) {
		total_bytes = available_bytes;
	}
	if (	!initialized									||	// The flash manager must be initialized
			ring.initialized								||	// Set up the ring only once
			operation != FLASH_OPERATION_IDLE				||	// Setup needs exclusive access to flash
			block_bytes == 0									||	// A block must contain data
			block_bytes > sizeof(ring.pending.payload)		||	// A record must fit within a page
			total_bytes < 2 * W25Q32_FLASH_SECTOR_BYTES		||	// Keep the latest block while erasing another sector
			total_bytes > available_bytes					||	// The ring must fit in the reserved partition
			total_bytes % W25Q32_FLASH_SECTOR_BYTES != 0) {		// Erase requires whole sectors
		Error_Handler();
	}

	ring.block_bytes = block_bytes;
	ring.end_address = RING_START_ADDRESS + total_bytes;
	scan_ring();
	ring.initialized = true;
}

bool FlashManager_ringLoad(void* buffer) {
	if (	!ring.initialized					||	// The ring must be set up
			operation != FLASH_OPERATION_IDLE	||	// A blocking load needs exclusive access to flash
			buffer == NULL) {						// A destination buffer is required
		Error_Handler();
	}
	if (ring.latest_address == 0) {
		return false;
	}

	while (!W25Q32_read(ring.latest_address, &ring.readback, ring_record_bytes())) {}
	while (W25Q32_transfer_busy()) {}
	if (!ring_record_valid(&ring.readback)) {
		return false;
	}
	memcpy(buffer, ring.readback.payload, ring.block_bytes);
	return true;
}

bool FlashManager_ringSave(const void* buffer, bool* ready) {
	if (	!ring.initialized		||	// The ring must be set up
			buffer == NULL			||	// A source buffer is required
			ready == NULL			||	// A completion flag is required
			*ready) {					// The completion flag must start false
		Error_Handler();
	}
	if (operation != FLASH_OPERATION_IDLE) {
		return false;
	}

	ring.pending.header.magic = RING_RECORD_MAGIC;
	ring.pending.header.length_bytes = ring.block_bytes;
	ring.pending.header.sequence = 0;
	ring.step = RING_FIND_SLOT;
	if (ring.latest_address != 0) {
		ring.pending.header.sequence = ring.latest_sequence + 1;
		ring.step = RING_CHECK_LATEST;
	}
	memcpy(ring.pending.payload, buffer, ring.block_bytes);
	ring.pending.header.crc = ring_crc(&ring.pending);
	ring.ready = ready;
	operation = FLASH_OPERATION_RING_SAVE;
	return true;
}
