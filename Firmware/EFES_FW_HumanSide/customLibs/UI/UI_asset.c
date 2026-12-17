#include "UI_asset.h"
#include "st7789.h"
#include "FlashAssetManager.h"
#include "main.h"

#define UI_ASSET_STRIP_ROWS			2
#define UI_ASSET_BUFFER_BYTES		(ST7789_WIDTH * UI_ASSET_STRIP_ROWS * 3)
#define UI_ASSET_PALETTE_BYTES		32

typedef enum {
	UI_ASSET_IDLE,
	UI_ASSET_LOADING,
	UI_ASSET_DRAWING,
	UI_ASSET_DONE,
	UI_ASSET_SLIDESHOW_PLAY,
	UI_ASSET_SLIDESHOW_WAIT
} UI_AssetState;

static uint32_t asset_buffers[2][UI_ASSET_BUFFER_BYTES / 4];
static UI_AssetState state = UI_ASSET_IDLE;

static bool cancelled;
static bool read_ready;
static bool read_started;
static GraphicAsset external_view;
static GraphicAssetId request_asset;
static uint16_t request_x;
static uint16_t request_y;
static int16_t request_angle;
static uint16_t request_background;
static uint16_t request_color;
static bool request_symbol;
static uint8_t request_flash_id;
static uint32_t request_length;

static uint8_t show_flash_id;
static uint16_t show_x;
static uint16_t show_y;
static uint16_t show_width;
static uint16_t show_page_height;
static uint16_t show_page_count;
static uint16_t show_period_ms;
static uint16_t show_page;
static uint16_t show_read_row;
static uint16_t show_send_row;
static bool show_sending;
static bool show_ready;
static uint32_t show_page_start_ms;
static uint32_t show_next_page_ms;

static const GraphicAssetInfo* get_info(GraphicAssetId asset) {
	if ((unsigned)asset == ASSET_INVALID || (unsigned)asset >= ASSET_COUNT) {
		Error_Handler();
	}
	return &GraphicAssetInfos[asset];
}

const GraphicAssetInfo* UI_asset_getInfo(GraphicAssetId asset) {
	return get_info(asset);
}

static uint8_t* strip_buffer(uint16_t row) {
	return (uint8_t*)asset_buffers[(row / UI_ASSET_STRIP_ROWS) % 2];
}

static uint16_t strip_rows(uint16_t height, uint16_t row) {
	uint16_t rows = height - row;
	if (rows > UI_ASSET_STRIP_ROWS) {
		rows = UI_ASSET_STRIP_ROWS;
	}
	return rows;
}

void UI_asset_cancel(void) {
	if (state == UI_ASSET_IDLE) {
		return;
	}
	if (state == UI_ASSET_DONE) {
		state = UI_ASSET_IDLE;
		return;
	}
	if (state == UI_ASSET_LOADING) {
		if (read_ready) {
			read_ready = false;
			read_started = false;
			state = UI_ASSET_IDLE;
		} else if (!read_started) {
			state = UI_ASSET_IDLE;
		} else {
			cancelled = true;
		}
		return;
	}
	if (state == UI_ASSET_DRAWING) {
		cancelled = true;
	}
}

bool UI_asset_needsProcess(void) {
	return state == UI_ASSET_LOADING ||
			state == UI_ASSET_DRAWING ||
			state == UI_ASSET_SLIDESHOW_PLAY ||
			state == UI_ASSET_SLIDESHOW_WAIT;
}

static void start_draw(GraphicAssetId asset, uint16_t x, uint16_t y,
		int16_t angle_deci_deg, uint16_t background, bool symbol, uint16_t color) {
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		Error_Handler();
	}
	const GraphicAssetInfo* info = get_info(asset);
	if (info->flash_id == 0) {
		const GraphicAsset* internal = &Assets[asset];
		if (symbol) {
			ST7789_DrawSymbol(x, y, internal, color, background);
		} else {
			ST7789_DrawAsset(x, y, internal, angle_deci_deg, background);
		}
		cancelled = false;
		state = UI_ASSET_DRAWING;
		return;
	}
	uint32_t length = UI_ASSET_PALETTE_BYTES + (uint32_t)info->width * info->height;
	if (length > UI_ASSET_BUFFER_BYTES) {
		Error_Handler();
	}
	request_asset = asset;
	request_x = x;
	request_y = y;
	request_angle = angle_deci_deg;
	request_background = background;
	request_color = color;
	request_symbol = symbol;
	request_flash_id = info->flash_id;
	request_length = length;
	read_ready = false;
	read_started = false;
	cancelled = false;
	state = UI_ASSET_LOADING;
	read_started = FlashAssetManager_read((FlashAssetId)request_flash_id, 0,
			asset_buffers[0], request_length, &read_ready);
}

bool UI_asset_draw(uint16_t x, uint16_t y, GraphicAssetId asset,
		int16_t angle_deci_deg, uint16_t background) {
	if (state == UI_ASSET_DONE) {
		state = UI_ASSET_IDLE;
		return true;
	}
	if (state != UI_ASSET_IDLE) {
		return false;
	}
	start_draw(asset, x, y, angle_deci_deg, background, false, 0);
	return false;
}

bool UI_asset_drawSymbol(uint16_t x, uint16_t y, GraphicAssetId asset,
		uint16_t color, uint16_t background) {
	if (state == UI_ASSET_DONE) {
		state = UI_ASSET_IDLE;
		return true;
	}
	if (state != UI_ASSET_IDLE) {
		return false;
	}
	start_draw(asset, x, y, 0, background, true, color);
	return false;
}

static void process_loading(void) {
	if (!read_started) {
		read_started = FlashAssetManager_read((FlashAssetId)request_flash_id, 0,
				asset_buffers[0], request_length, &read_ready);
		if (!read_started) {
			return;
		}
	}
	if (!read_ready) {
		return;
	}
	read_ready = false;
	read_started = false;
	if (cancelled) {
		cancelled = false;
		state = UI_ASSET_IDLE;
		return;
	}

	uint16_t* palette = (uint16_t*)asset_buffers[0];
	for (uint8_t i = 0; i < 16; i++) {
		palette[i] = (uint16_t)((palette[i] >> 8) | (palette[i] << 8));
	}
	const GraphicAssetInfo* info = &GraphicAssetInfos[request_asset];
	external_view.data = (const uint8_t*)asset_buffers[0] + UI_ASSET_PALETTE_BYTES;
	external_view.palette = palette;
	external_view.width = info->width;
	external_view.height = info->height;
	external_view.stride = info->width;

	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		Error_Handler();
	}
	if (request_symbol) {
		ST7789_DrawSymbol(request_x, request_y, &external_view, request_color,
				request_background);
	} else {
		ST7789_DrawAsset(request_x, request_y, &external_view, request_angle,
				request_background);
	}
	state = UI_ASSET_DRAWING;
}

static void process_drawing(void) {
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		return;
	}
	if (cancelled) {
		cancelled = false;
		state = UI_ASSET_IDLE;
	} else {
		state = UI_ASSET_DONE;
	}
}

static void start_slideshow_page(void) {
	show_read_row = 0;
	show_send_row = 0;
	show_sending = false;
	show_ready = false;
	show_page_start_ms = HAL_GetTick();
	ST7789_BeginRGB666(show_x, show_y, show_width, show_page_height);
}

static void process_slideshow_play(void) {
	uint16_t row_bytes = show_width * 3;
	if (show_sending && ST7789_RGB666DMAFinished()) {
		ST7789_FinishRGB666DMA();
		show_sending = false;
	}
	if (show_ready && !show_sending) {
		uint16_t rows = strip_rows(show_page_height, show_send_row);
		ST7789_StartRGB666DMA(strip_buffer(show_send_row), rows * row_bytes);
		show_send_row += rows;
		show_ready = false;
		show_sending = true;
	}
	if (show_read_row == show_send_row && show_read_row < show_page_height) {
		uint16_t rows = strip_rows(show_page_height, show_read_row);
		uint32_t offset = ((uint32_t)show_page * show_page_height + show_read_row) * row_bytes;
		if (FlashAssetManager_read((FlashAssetId)show_flash_id, offset,
				strip_buffer(show_read_row), rows * row_bytes, &show_ready)) {
			show_read_row += rows;
		}
	}
	if (show_send_row == show_page_height && !show_sending) {
		ST7789_EndRGB666();
		show_page++;
		if (show_page >= show_page_count) {
			ST7789_SetRGB666(false);
			state = UI_ASSET_DONE;
			return;
		}
		uint32_t deadline = show_page_start_ms + show_period_ms;
		if (HAL_GetTick() >= deadline) {
			start_slideshow_page();
		} else {
			show_next_page_ms = deadline;
			state = UI_ASSET_SLIDESHOW_WAIT;
		}
	}
}

static void process_slideshow_wait(void) {
	if (HAL_GetTick() < show_next_page_ms) {
		return;
	}
	start_slideshow_page();
	state = UI_ASSET_SLIDESHOW_PLAY;
}

void UI_asset_process(void) {
	switch (state) {
		case UI_ASSET_LOADING:
			process_loading();
			break;
		case UI_ASSET_DRAWING:
			process_drawing();
			break;
		case UI_ASSET_SLIDESHOW_PLAY:
			process_slideshow_play();
			break;
		case UI_ASSET_SLIDESHOW_WAIT:
			process_slideshow_wait();
			break;
		default:
			break;
	}
}

bool UI_asset_slideshow(uint16_t x, uint16_t y, GraphicAssetId asset, uint16_t period_ms) {
	if (state == UI_ASSET_DONE) {
		state = UI_ASSET_IDLE;
		return true;
	}
	if (state != UI_ASSET_IDLE) {
		return false;
	}
	const GraphicAssetInfo* info = get_info(asset);
	if (	info->flash_id == 0 ||
			info->width == 0 ||
			info->height == 0 ||
			info->frames == 0 ||
			info->height % info->frames != 0) {
		Error_Handler();
	}
	if ((uint32_t)info->width * 3 * UI_ASSET_STRIP_ROWS > UI_ASSET_BUFFER_BYTES) {
		Error_Handler();
	}
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		Error_Handler();
	}
	show_flash_id = info->flash_id;
	show_x = x;
	show_y = y;
	show_width = info->width;
	show_page_height = info->height / info->frames;
	show_page_count = info->frames;
	show_period_ms = period_ms;
	show_page = 0;
	ST7789_SetRGB666(true);
	start_slideshow_page();
	state = UI_ASSET_SLIDESHOW_PLAY;
	return false;
}
