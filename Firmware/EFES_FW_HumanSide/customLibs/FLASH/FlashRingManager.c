#include "FlashRingManager.h"
#include "FlashAccess.h"
#include "W25Q32_flash.h"
#include "main.h"

#include <string.h>

#define RING_RECORD_MAGIC 	0x31474E52
#define RING_CRC_POLYNOMIAL	0xEDB88320
#define RING_MAX_VERIFY_ERRORS 5

_Noreturn void Error_Handler(void);

typedef struct {
	uint32_t magic;			// Fixed signature, const for each Record, used to discard random values saved
	uint32_t crc;			// CRC Value of the Record, used to check the validity of the record
	uint32_t length_bytes;	// Number of bytes saved in the Record (to avoid considering valid record with different format than the requested one!)
	uint32_t ID;			// ID of the Record. Each record has the ID of the previous Record + 1 (so records are ordered and the most recent can always be found!)
} RingRecordHeader;

// Reserve RAM for the largest record, which fits in one flash page
// Ring setup sets the payload size used for each transfer
typedef struct {
	RingRecordHeader header;
	uint8_t payload[W25Q32_PAGE_BYTES - sizeof(RingRecordHeader)];
} RingRecord;

typedef enum {
	RING_READ_NEXT_RECORD,	// Check the next record (where I should write next record), because if not empty, I must erase its Flash block!
	RING_ERASE_SECTOR,		// Erase, if necessary to make room for next record
	RING_PROGRAM,			// Write the record in Flash
	RING_VERIFY				// Read the record from memory, to make sure it was corretly written
} Ring_Load_Phases;	

typedef struct {
	bool				initialized;		// Ring setup is complete
	size_t				record_bytes;		// Number of bytes per record in the Ring
	size_t				total_records;		// Number of records in the ring
	uint32_t			start_address;		// First sector after the assets
	bool				currentRecord_found;	// Is there a valid record 
	uint32_t			currentRecord_addr;	// Address of the current Record
	uint32_t			currentRecord_ID;	// ID of the current Record 
	Ring_Load_Phases	loadPhases;			// Phase of the Load (Write) of new Records in the Ring 
	unsigned int		verify_errors;		// Failed write verifications for this save
	RingRecord			recordToLoad;			// Record to be Loaded
	bool*				ready;				// Completion flag for operations (shared with calling processes, so the completion of operation can be checked automatically)
	RingRecord			readback;			// Buffer where records are read from Flash
} FlashRing;

// Read request state
static bool			transfer_started;	// The driver accepted the DMA read
static uint32_t		request_address;	// Address of the current flash operation
static void*		read_buffer;	// Caller's buffer where the data is written
static size_t		read_length;	// Number of bytes to read
static bool*		read_ready;		// Caller's flag set to true when the read completes

static FlashRing ring;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static size_t ring_sector_count(void) {
	// Record per Page = floor (W25_bytes_per_page / bytes_per_record)
	size_t records_per_page		= W25Q32_PAGE_BYTES / (sizeof(RingRecordHeader) + ring.record_bytes);
	size_t pages_per_sector		= W25Q32_FLASH_SECTOR_BYTES / W25Q32_PAGE_BYTES;

	// records_per_sector = records_per_page * pages_per_sector
	size_t records_per_sector	= records_per_page * pages_per_sector;

	// sectors = ceil(total_records / records_per_sector)
	return (ring.total_records + records_per_sector - 1) / records_per_sector;
}

static size_t ring_total_bytes(void) {
	return ring_sector_count() * W25Q32_FLASH_SECTOR_BYTES;
}

// CRC-32 (IEEE) over the ID and payload bytes
// crc starts at 0xFFFFFFFF and is XORed with each byte in turn
// For each bit: crc = (crc >> 1) ^ (0xEDB88320 if the low bit was 1, else 0)
static uint32_t ring_crc(const RingRecord* record) {
	const uint8_t* bytes = (const uint8_t*)record;
	uint32_t crc = UINT32_MAX;
	for (size_t i = offsetof(RingRecordHeader, ID); i < (sizeof(RingRecordHeader) + ring.record_bytes); i++) {
		crc ^= bytes[i];
		for (unsigned int bit = 0; bit < 8; bit++) {
			uint32_t mask = 0U - (crc & 1);
			crc = (crc >> 1) ^ (RING_CRC_POLYNOMIAL & mask);
		}
	}
	return ~crc;
}

static bool ring_record_valid(const RingRecord* record) {
	return record->header.magic 		== RING_RECORD_MAGIC &&
		   record->header.length_bytes 	== ring.record_bytes &&
		   record->header.crc 			== ring_crc(record);
}

static uint32_t next_ring_address(uint32_t address) {
	size_t record_bytes = sizeof(RingRecordHeader) + ring.record_bytes;
	size_t page_offset = address % W25Q32_PAGE_BYTES;
	if (page_offset + 2 * record_bytes > W25Q32_PAGE_BYTES) {
		address += W25Q32_PAGE_BYTES - page_offset;
	} else {
		address += record_bytes;
	}
	if (address == ring.start_address + ring_total_bytes()) {
		address = ring.start_address;
	}
	return address;
}

static bool ring_slot_erased(void) {
	// Define a vector of bytes with the bytes in the payload of the just read Record from
	// memory,, in order to simplify the access to each byte
	const uint8_t* bytes = (const uint8_t*)&ring.readback;
	for (size_t i = 0; i < (sizeof(RingRecordHeader) + ring.record_bytes); i++) {
		// If at least one byte is not 0xFF, the slot is not erased!!
		if (bytes[i] != UINT8_MAX) {
			return false;
		}
	}
	return true;
}

// Compare the valid Record in readback with the most recent Record found so far
static bool check_ring_record(uint32_t candidate_addr) {
	uint32_t ID = ring.readback.header.ID;
	bool newer;

	// if there is no record already, the candidate is the newer
	if (!ring.currentRecord_found) {
		newer = true;
	} else {
		// Near the wrap, a smaller ID can follow the current ID
		// Unsigned subtraction counts the steps in each direction across zero
		uint32_t steps_forward = ID - ring.currentRecord_ID;
		uint32_t steps_backward = ring.currentRecord_ID - ID;
		newer = steps_forward < steps_backward;
	}

	// Keep the candidate_addr and ID of the most recent Record found
	if (newer) {
		ring.currentRecord_addr = candidate_addr;
		ring.currentRecord_ID = ID;
		ring.currentRecord_found = true;
	}
	return newer;
}

static void scan_ring(void) {
	size_t record_bytes = sizeof(RingRecordHeader) + ring.record_bytes;

	uint32_t end_address = ring.start_address + ring_total_bytes();

	// Loop through all the Ring Sectors, to find the most recent one (if there is any)
	bool older_sector_found = false;
	for (	uint32_t address = ring.start_address;
		 	(address < end_address) && (!older_sector_found);
		 	address += W25Q32_FLASH_SECTOR_BYTES) {
		
		// Loop inside the Sector, up until the first valid record is found!
		uint32_t candidate	= address;
		uint32_t sector_end	= address + W25Q32_FLASH_SECTOR_BYTES;
		bool	continue_search;
		bool	valid_record;
		do {
			// Read the current record 
			while (!W25Q32_read(candidate, &ring.readback, record_bytes)) {}

			// Wait for the read to finish up
			while (W25Q32_transfer_busy()) {}
			
			// Check if the record is valid, unless continue the search
			valid_record = ring_record_valid(&ring.readback);
			if (valid_record) {
				// First valid record of the Sector is found, stop the search!
				continue_search = false;
			} else if ((candidate == address) && ring_slot_erased()) {
				// This is the first Record of the Sector and it is erased, so stop the search!
				continue_search	= false;
			} else {
				// Continue the search if there are new Records in the sector
				candidate		= next_ring_address(candidate);
				continue_search	= candidate > address && candidate < sector_end;
			}
		} while (continue_search);
		
		// If a valid record is found, check if it is more recent than most recent candidate we have
		// up until now. 
		// If not, the sector of the previous candidate contains the most recent record
		if (valid_record) {
			older_sector_found = !check_ring_record(candidate);
		}
	}

	// Check if a valid record was found
	if (!ring.currentRecord_found) {
		return;
	}

	// Loop inside the Sector, in order to find the most recent record inside of it!
	uint8_t page[W25Q32_PAGE_BYTES];
	uint32_t sector_address	= ring.currentRecord_addr - ring.currentRecord_addr % W25Q32_FLASH_SECTOR_BYTES;
	uint32_t sector_end		= sector_address + W25Q32_FLASH_SECTOR_BYTES;
	
	// Loop one page at the time
	for (uint32_t address = sector_address; address < sector_end; address += sizeof(page)) {
		while (!W25Q32_read(address, page, sizeof(page))) {}
		while (W25Q32_transfer_busy()) {}

		// Search each Record inside a page!
		for (size_t offset = 0; offset + record_bytes <= sizeof(page); offset += record_bytes) {
			memcpy(&ring.readback, page + offset, record_bytes);
			if (ring_record_valid(&ring.readback)) {
				check_ring_record(address + offset);
			}
		}
	}
}



static void process_ring_load(void) {
	size_t record_bytes = sizeof(RingRecordHeader) + ring.record_bytes;
	
	// Execute different operations beased on the current state of the Ring Load operation
	switch (ring.loadPhases) {
		
		// Read the next record, in order to check if it is empty (if not, 
		// I need to erase before write)
		case RING_READ_NEXT_RECORD:
			// Check if the read already started, and if not start it
			if (!transfer_started) {
				transfer_started = W25Q32_read(request_address, &ring.readback, record_bytes);
			
			// Check if the read fnished
			} else if (!W25Q32_transfer_busy()) {
				transfer_started = false;	// indicate that there are no more active communications with Flash
				
				// Check if the Record is erased, and if so, use it for writing
				if (ring_slot_erased()) {
					ring.loadPhases = RING_PROGRAM;

				// The record is not empty, but if it is the first in the Sector, erase the sector
				} else if (request_address % W25Q32_FLASH_SECTOR_BYTES == 0) {
					// The next sector can be reclaimed while the latest record stays intact
					if (ring.currentRecord_found &&
						request_address / W25Q32_FLASH_SECTOR_BYTES == ring.currentRecord_addr / W25Q32_FLASH_SECTOR_BYTES) {
						request_address += W25Q32_FLASH_SECTOR_BYTES;
						if (request_address == ring.start_address + ring_total_bytes()) {
							request_address = ring.start_address;
						}
					} else {
						ring.loadPhases = RING_ERASE_SECTOR;
					}
				
				// If the Record is not empty and can not be erased, just continue the search for
				// Slot to write	
				} else {
					// Skip a slot left by an interrupted write
					request_address = next_ring_address(request_address);
				}
			}
			break;
		
		// Erase the Sector, in order to be alble to write it again
		case RING_ERASE_SECTOR:
			if (W25Q32_erase(W25Q32_ERASE_SECTOR, request_address)) {
				ring.loadPhases = RING_PROGRAM;
			}
			break;
		
		// Write the Record on the first available slot (defined in previoous pphases)
		case RING_PROGRAM:
			if (W25Q32_program(request_address, &ring.recordToLoad, record_bytes)) {
				ring.loadPhases = RING_VERIFY;
			}
			break;

		// Read again the just written record, in order to make sure it is correct
		case RING_VERIFY:
			if (!transfer_started) {
				transfer_started = W25Q32_read(request_address, &ring.readback, record_bytes);
			} else if (!W25Q32_transfer_busy()) {
				transfer_started = false;
				
				// Check if the Record was writtem as expected
				if (memcmp(&ring.recordToLoad, &ring.readback, record_bytes) != 0) {
					ring.verify_errors++;

					// If the write failed for too many times, just generate fatal error
					if (ring.verify_errors > RING_MAX_VERIFY_ERRORS) {
						Error_Handler();
					}

					// Skip the failed slot, which may contain partially programmed bits,
					// and try writing again
					request_address = next_ring_address(request_address);
					ring.loadPhases = RING_READ_NEXT_RECORD;
				} else {
					// FInsh the write operation and free up the library to accept other requests
					ring.currentRecord_addr		= request_address;
					ring.currentRecord_ID		= ring.recordToLoad.header.ID;
					ring.currentRecord_found 	= true;
					*ring.ready				 	= true;
					flash_operation 			= FLASH_OPERATION_IDLE;
				}
			}
			break;

		default:
			Error_Handler();
	}
}



// =========================================================================
// ----------------------------- PUBLIC FUNCTIONS --------------------------
// =========================================================================


void FlashRingManager_process(void) {
	// If a request is recordToLoad, handle it
	switch (flash_operation) {
		case FLASH_OPERATION_IDLE:
			break;

		case FLASH_OPERATION_RING_READ:	// A read request must be recordToLoad
			if (!transfer_started) {
				transfer_started = W25Q32_read(request_address, read_buffer, read_length);
			} else if (!W25Q32_transfer_busy()) {	// The read must finish before the buffer is ready
				transfer_started = false;
				// Set the Completion Flag, so the user of this data can know the data
				// are ready
				*read_ready = true;

				// Set the FlashManager as ready to receive new operations
				flash_operation = FLASH_OPERATION_IDLE;
			}
			break;

		case FLASH_OPERATION_RING_SAVE:
			process_ring_load();
			break;

		default:
			break;
	}
}

void FlashRingManager_setup(uint32_t assets_end, size_t request_recordBytes, size_t request_totalRecords) {
	if (	sizeof(RingRecord) != W25Q32_PAGE_BYTES		||	// The largest record must occupy exactly one page
			assets_end == 0								||	// Leave room for the catalog header
			assets_end > W25Q32_FLASH_SIZE_BYTES			||	// The assets must fit in flash
			ring.initialized								||	// Set up the ring only once
			flash_operation != FLASH_OPERATION_IDLE				||	// Setup needs exclusive access to flash
			request_recordBytes == 0								||	// A record must contain data
			request_recordBytes > sizeof(ring.recordToLoad.payload)) {		// A record must fit within a page
		Error_Handler();
	}

	// Place the Ring start at the first empty Flash Sector after the Assets!
	// start_address = ceil(assets_end / sector_bytes) * sector_bytes
	ring.start_address = ((assets_end + W25Q32_FLASH_SECTOR_BYTES - 1) / W25Q32_FLASH_SECTOR_BYTES) *
						 W25Q32_FLASH_SECTOR_BYTES;
	
	// Define the Record Payload size in bytes
	ring.record_bytes = request_recordBytes;

	// Define if the Flash can hold the required Ring (If the ring occupies more space than 
	// available in the Flash, generarte fatal error)
	// Records can not be across pages, to guarantee simple writes (Flash can only write
	// 1 Flash page at the time)
	const size_t available_bytes = W25Q32_FLASH_SIZE_BYTES - ring.start_address;
	size_t records_per_page = W25Q32_PAGE_BYTES / (sizeof(RingRecordHeader) + ring.record_bytes);	// How many records per page, rounding DOWN 
	size_t max_records = (available_bytes / W25Q32_PAGE_BYTES) * records_per_page;
	
	// Check if the user required the whole free Flash space to be used 
	if (request_totalRecords == FLASH_MANAGER_RING_ALL_BLOCKS) {
		request_totalRecords = max_records;
	}

	// If the number of required records is greater than what the Flash can hold, generate 
	// fatal error 
	if (request_totalRecords > max_records) {
		Error_Handler();
	}
	ring.total_records = request_totalRecords;

	// Check if the Ring span across at least 2 sector
	// This is required because when one sector is erased, at least another one must remain
	// intact to maintain the memory of the most recent record
	if (ring_sector_count() < 2) {
		Error_Handler();
	}

	// Scan the ring to find the most recent sample, if there is already at least one
	// previously saved sample
	scan_ring();

	ring.initialized = true;
}

bool FlashRingManager_load(void* buffer, bool* ready, bool* found) {
	if (	!ring.initialized		||	// The ring must be set up
			buffer == NULL			||	// A destination buffer is required
			ready == NULL			||	// A completion flag is required
			found == NULL			||	// A record presence flag is required
			found == ready			||	// Each result needs its own flag
			*ready) {					// The completion flag must start false
		Error_Handler();
	}

	// Check if the Fash Manager can accept new reqests
	if (flash_operation != FLASH_OPERATION_IDLE) {	// A recording load needs exclusive access to flash
		return false;
	}

	// Check if the Ring has at least one valid record. If not, the load returns a failure!
	*found = ring.currentRecord_found;
	if (!*found) {
		return true;
	}

	// Prepare a Read operation of the Flash, in order to read the most recent record
	request_address	= ring.currentRecord_addr + sizeof(RingRecordHeader);	
	read_buffer		= buffer;
	read_length		= ring.record_bytes;
	read_ready		= ready;
	flash_operation		= FLASH_OPERATION_RING_READ;

	// Start processing the request!
	FlashRingManager_process();

	return true;
}

bool FlashRingManager_save(const void* buffer, bool* ready) {
	if (	!ring.initialized		||	// The ring must be set up
			buffer == NULL			||	// A source buffer is required
			ready == NULL			||	// A completion flag is required
			*ready) {					// The completion flag must start false
		Error_Handler();
	}
	
	// Check if the Fash Manager can accept new reqests
	if (flash_operation != FLASH_OPERATION_IDLE) {	// A recording load needs exclusive access to flash
		return false;
	}

	// Copy the input Record Payload into the memory space used by Flash Memory as
	// record to be loaded
	memcpy(ring.recordToLoad.payload, buffer, ring.record_bytes);

	// Prepare the header for the Record to be saved
	ring.recordToLoad.header.magic			= RING_RECORD_MAGIC;
	ring.recordToLoad.header.length_bytes	= ring.record_bytes;
	if (ring.currentRecord_found) {
		// If there is already a Record in the Ring, the new record ID 
		// is previousRecord_ID + 1
		ring.recordToLoad.header.ID = ring.currentRecord_ID + 1;
		request_address = next_ring_address(ring.currentRecord_addr);
	} else {
		ring.recordToLoad.header.ID = 0;
		request_address = ring.start_address;
	}
	ring.recordToLoad.header.crc			= ring_crc(&ring.recordToLoad);
	
	// Prepare the Flash Manager to exeute the Ring Load operation
	ring.verify_errors	= 0;
	ring.loadPhases 	= RING_READ_NEXT_RECORD;
	ring.ready			= ready;
	flash_operation		= FLASH_OPERATION_RING_SAVE;

	// Start processing the request!
	FlashRingManager_process();

	return true;
}
