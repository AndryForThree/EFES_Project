#include "FlashManager.h"
#include "W25Q32_flash.h"
#include "main.h"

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
	FLASH_OPERATION_READ
} FlashOperation;

// General state of the Library
static bool	initialized;		// Is the FlashManager library initialized?
static FlashOperation operation;	// Current Flash Manager operation
static bool	transfer_started;	// Is the operation actually started on physical Flash (SPI is communicating?)?
	
// Asset Manager state
static FlashCatalog catalog;								// Asset catalog downloaded from the Flash
				
// Read request state
static uint32_t		read_address;	// Start address of the read in Flash
static void*		read_buffer;	// Caller's buffer where the data is written
static size_t		read_length;	// Number of bytes to read
static bool*		read_ready;		// Caller's flag set to true when the read completes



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
				end_offset > W25Q32_FLASH_SIZE_BYTES) {						// All asset data must fit in Flash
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
			default:
				Error_Handler();
		}

		// Require positive image dimensions and complete 16-bit PCM samples
		switch (asset->format) {
			case FLASH_FORMAT_PALETTE4_ALPHA4:	// Image-Format asset
			case FLASH_FORMAT_RGB565:			// Image-Format asset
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
