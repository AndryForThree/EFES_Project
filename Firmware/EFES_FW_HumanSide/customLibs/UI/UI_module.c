#include "main.h"
#include "UI_module.h"
#include "UI_private.h"
#include "App.h"
#include "tim.h"
#include "UI_home.h"
#include "UI_sensor.h"
#include "UI_steering.h"
#include "UI_settings.h"
#include "st7789.h"
#include "FlashManager.h"
#include <stdio.h>

#define STARTUP_ROWS_PER_READ 2
#define STARTUP_SYMBOL_MS 650
#define STARTUP_TEXT_MS 1600
#define STARTUP_FADE_MS 450
#define STARTUP_END_MS 3400
#define STARTUP_DISPLAY_TEST_HOLD_MS 1000

typedef enum {
	STARTUP_DISPLAY_TEST,
	STARTUP_DISPLAY_TEST_SEND,
	STARTUP_DISPLAY_TEST_HOLD,
	STARTUP_OPEN,
	STARTUP_STREAM,
	STARTUP_FRAME_END,
	STARTUP_RESTORE_RGB666,
	STARTUP_WAIT,
	STARTUP_DONE
} UI_StartupPhase;

typedef struct {
	FlashAssetId asset;
	uint16_t x;
	uint16_t y;
	uint16_t width;
	uint16_t height;
	uint32_t start_ms;
	uint16_t frames;
} UI_StartupLayer;

// Use the bounds and frame counts generated from the startup SVGs
static const UI_StartupLayer startup_layers[] = {
	{
		.asset = FLASH_ASSET_SBW_STARTUP_BACKGROUND,
		.width = FLASH_ASSET_SBW_STARTUP_BACKGROUND_WIDTH,
		.height = FLASH_ASSET_SBW_STARTUP_BACKGROUND_HEIGHT
	},
	{
		.asset = FLASH_ASSET_SBW_STARTUP_SYMBOL,
		.x = FLASH_ASSET_SBW_STARTUP_SYMBOL_X,
		.y = FLASH_ASSET_SBW_STARTUP_SYMBOL_Y,
		.width = FLASH_ASSET_SBW_STARTUP_SYMBOL_WIDTH,
		.height = FLASH_ASSET_SBW_STARTUP_SYMBOL_HEIGHT / FLASH_ASSET_SBW_STARTUP_SYMBOL_FRAMES,
		.frames = FLASH_ASSET_SBW_STARTUP_SYMBOL_FRAMES,
		.start_ms = STARTUP_SYMBOL_MS
	},
	{
		.asset = FLASH_ASSET_SBW_STARTUP_TEXT,
		.x = FLASH_ASSET_SBW_STARTUP_TEXT_X,
		.y = FLASH_ASSET_SBW_STARTUP_TEXT_Y,
		.width = FLASH_ASSET_SBW_STARTUP_TEXT_WIDTH,
		.height = FLASH_ASSET_SBW_STARTUP_TEXT_HEIGHT / FLASH_ASSET_SBW_STARTUP_TEXT_FRAMES,
		.frames = FLASH_ASSET_SBW_STARTUP_TEXT_FRAMES,
		.start_ms = STARTUP_TEXT_MS
	}
};

typedef enum {
	RENDER_IDLE,
	RENDER_CLEAR,
	RENDER_PAGE
} UI_RenderPhase;

typedef struct {
	// Page currently allowed to use the display
	App_Page		page;

	// General status of the UI FSM
	UI_RenderPhase	phase;
	volatile bool	refresh_pending;

	// Main refresh period
	uint16_t		refresh_period_ms;
} UI_Context;

static UI_Context ui;
static UI_StartupPhase startup_phase;
static uint8_t startup_background[ST7789_WIDTH * STARTUP_ROWS_PER_READ * 3];
static uint8_t startup_pixels[ST7789_WIDTH * STARTUP_ROWS_PER_READ * 3];
static uint16_t startup_row;
static uint8_t startup_layer_index;
static bool startup_ready;
static uint32_t startup_tick;
static uint32_t startup_next_frame_ms;
static uint16_t startup_frame;
static uint32_t startup_render_tick;
static uint32_t startup_background_ms;
static uint32_t startup_background_read_tick;
static uint32_t startup_background_read_ms;
static uint32_t startup_render_ms;
static uint32_t startup_display_test_tick;
static uint16_t startup_next_read_row;
static bool startup_display_sending;
static bool startup_background_read_pending;

static uint8_t* startup_strip_buffer(uint16_t row) {
	if ((row / STARTUP_ROWS_PER_READ) % 2 == 0) {
		return startup_background;
	}
	return startup_pixels;
}

static uint16_t startup_strip_rows(uint16_t height, uint16_t row) {
	uint16_t rows = height - row;
	if (rows > STARTUP_ROWS_PER_READ) {
		rows = STARTUP_ROWS_PER_READ;
	}
	return rows;
}

static bool stream_startup_frame(const UI_StartupLayer* layer) {
	uint16_t row_bytes = layer->width * 3;
	if (startup_display_sending && ST7789_RGB666DMAFinished()) {
		ST7789_FinishRGB666DMA();
		startup_display_sending = false;
	}

	if (startup_ready && startup_background_read_pending) {
		if (startup_layer_index == 0) {
			startup_background_read_ms += HAL_GetTick() - startup_background_read_tick;
		}
		startup_background_read_pending = false;
	}

	if (startup_ready && !startup_display_sending) {
		uint16_t rows = startup_strip_rows(layer->height, startup_row);
		ST7789_StartRGB666DMA(startup_strip_buffer(startup_row), rows * row_bytes);
		startup_row += rows;
		startup_ready = false;
		startup_display_sending = true;
	}

	// The outstanding read always targets the other buffer
	if (startup_next_read_row == startup_row && startup_next_read_row < layer->height) {
		uint16_t rows = startup_strip_rows(layer->height, startup_next_read_row);
		uint32_t offset = ((uint32_t)startup_frame * layer->height + startup_next_read_row) * row_bytes;
		if (FlashManager_read(layer->asset, offset, startup_strip_buffer(startup_next_read_row),
				rows * row_bytes, &startup_ready)) {
			startup_background_read_tick = HAL_GetTick();
			startup_background_read_pending = true;
			startup_next_read_row += rows;
		}
	}

	return startup_row == layer->height && !startup_display_sending;
}

static void process_startup(void) {
	const size_t layer_count = sizeof(startup_layers) / sizeof(startup_layers[0]);
	if (startup_phase == STARTUP_DISPLAY_TEST) {
		for (size_t i = 0; i < sizeof(startup_pixels); i += 3) {
			startup_pixels[i] = 0;
			startup_pixels[i + 1] = 64;
			startup_pixels[i + 2] = 192;
		}

		ST7789_SetRGB666(true);
		startup_display_test_tick = HAL_GetTick();
		ST7789_BeginRGB666(0, 0, ST7789_WIDTH, ST7789_HEIGHT);
		startup_phase = STARTUP_DISPLAY_TEST_SEND;
		return;
	}
	if (startup_phase == STARTUP_DISPLAY_TEST_SEND) {
		ST7789_SendRGB666(startup_pixels, sizeof(startup_pixels));
		startup_row += STARTUP_ROWS_PER_READ;
		if (startup_row < ST7789_HEIGHT) {
			return;
		}
		ST7789_EndRGB666();
		startup_row = 0;
		uint32_t elapsed_ms = HAL_GetTick() - startup_display_test_tick;

		char text[40];
		snprintf(text, sizeof(text), "%u DMA: %lu ms",
				(unsigned)(ST7789_HEIGHT / STARTUP_ROWS_PER_READ), (unsigned long)elapsed_ms);
		ST7789_SetRGB666(false);
		ST7789_WriteTextField(8, 226, 200, text, FONT_INTER_MEDIUM_10,
				ST7789_TEXT_LEFT, WHITE, UI_BACKGROUND);
		startup_display_test_tick = HAL_GetTick();
		startup_phase = STARTUP_DISPLAY_TEST_HOLD;
		return;
	}
	if (startup_phase == STARTUP_DISPLAY_TEST_HOLD) {
		if (ST7789_GetState() == ST7789_STATE_IDLE &&
				HAL_GetTick() - startup_display_test_tick >= STARTUP_DISPLAY_TEST_HOLD_MS) {
			startup_phase = STARTUP_OPEN;
		}
		return;
	}
	if (startup_phase == STARTUP_RESTORE_RGB666) {
		if (ST7789_GetState() == ST7789_STATE_IDLE) {
			ST7789_SetRGB666(true);
			startup_phase = STARTUP_WAIT;
		}
		return;
	}
	if (startup_phase == STARTUP_WAIT) {
		uint32_t elapsed_ms = HAL_GetTick() - startup_tick;
		if (elapsed_ms < startup_next_frame_ms) {
			return;
		}
		if (startup_layer_index == layer_count) {
			ST7789_SetRGB666(false);
			startup_phase = STARTUP_DONE;
			return;
		}

		const UI_StartupLayer* layer = &startup_layers[startup_layer_index];
		uint32_t elapsed_fade_ms = elapsed_ms - layer->start_ms;
		startup_frame = layer->frames - 1;
		if (elapsed_fade_ms < STARTUP_FADE_MS) {
			startup_frame = elapsed_fade_ms * layer->frames / STARTUP_FADE_MS - 1;
		}
		startup_phase = STARTUP_OPEN;
	}

	const UI_StartupLayer* layer = &startup_layers[startup_layer_index];
	switch (startup_phase) {
		case STARTUP_OPEN:
			startup_render_tick = HAL_GetTick();
			startup_next_read_row = 0;
			if (startup_layer_index == 0) {
				ST7789_SetRGB666(true);
			}
			ST7789_BeginRGB666(layer->x, layer->y, layer->width, layer->height);
			startup_phase = STARTUP_STREAM;
			break;
		case STARTUP_STREAM:
			if (stream_startup_frame(layer)) {
				startup_phase = STARTUP_FRAME_END;
			}
			break;

		case STARTUP_FRAME_END:
			ST7789_EndRGB666();
			startup_render_ms += HAL_GetTick() - startup_render_tick;
			startup_row = 0;
			startup_phase = STARTUP_WAIT;
			if (startup_layer_index == 0) {
				startup_tick = HAL_GetTick();
				startup_background_ms = startup_render_ms;
			}
			if (startup_layer_index == 0 || startup_frame + 1 == layer->frames) {
				startup_layer_index++;
				startup_next_frame_ms = STARTUP_END_MS;
				if (startup_layer_index < layer_count) {
					const UI_StartupLayer* next = &startup_layers[startup_layer_index];
					startup_next_frame_ms = next->start_ms + (STARTUP_FADE_MS + next->frames - 1) / next->frames;
				}
			} else {
				startup_next_frame_ms = layer->start_ms +
						(STARTUP_FADE_MS * (startup_frame + 2) + layer->frames - 1) / layer->frames;
			}
			if (startup_layer_index == layer_count || layer == &startup_layers[0]) {
				char text[96];
				snprintf(text, sizeof(text), "Sfondo: %lu ms   Lettura W25: %lu ms\nRendering totale: %lu ms",
						(unsigned long)startup_background_ms, (unsigned long)startup_background_read_ms,
						(unsigned long)startup_render_ms);
				ST7789_SetRGB666(false);
				ST7789_WriteString(0, 212, text, FONT_INTER_MEDIUM_10, WHITE, UI_BACKGROUND);
				startup_phase = STARTUP_RESTORE_RGB666;
			}
			break;
		default:
			Error_Handler();
	}
}
// =======================================================================
// UI public API
// =======================================================================

void UI_Init(void) {
	ui				= (UI_Context){0};	// Initialize the UI status as all 0's
	ui.phase		= RENDER_CLEAR;		// Start by clearing the Display
	startup_phase = STARTUP_DISPLAY_TEST;
	startup_layer_index = 0;
	startup_frame = 0;
	startup_background_read_ms = 0;
	startup_next_read_row = 0;
	startup_display_sending = false;
	startup_background_read_pending = false;
	startup_render_ms = 0;
	startup_row = 0;
	startup_ready = false;

	// Initialize every page and its presentation data
	UI_Home_Init		(APP_PAGE_HOME);
	UI_Sensor_Init		(APP_PAGE_SENSOR);
	UI_Steering_Init	(APP_PAGE_STEERING);
	UI_Settings_Init	(APP_PAGE_SETTINGS);

	ui.refresh_period_ms = APP_REFRESH_DEFAULT_MS;
	
	// Initioalize the TIM6, used as repetitive timer to start the rendering of the
	// current page/situation of UI, with the period defined by the AppView refresh
	// rate field
	__HAL_TIM_CLEAR_FLAG(&htim6, TIM_FLAG_UPDATE);
	HAL_NVIC_ClearPendingIRQ(TIM6_DAC_IRQn);
	if (HAL_TIM_Base_Start_IT(&htim6) != HAL_OK) {
		Error_Handler();
	}
}



void UI_Process(void) {
	if (startup_phase != STARTUP_DONE) {
		process_startup();
		return;
	}

	// Retrive the most recent App state
	App_View view;
	App_GetView(&view);

	// Check if the Rendering Frequency is changed
	if (view.UI_refresh_period_ms != ui.refresh_period_ms) {
		// If App requested a Rendering Frequency change, 
		// just change it in the UI state 
		UI_SetRefreshPeriod(view.UI_refresh_period_ms);
		ui.refresh_period_ms = view.UI_refresh_period_ms;	
		
		// Require an immediate re-render, in order to avoid long waits after 
		// rendering period change!
		ui.refresh_pending = true;	
	}

	// If the Page requested by the App changes, immediately start the procedure
	// to change page (do not wait for the current page to finish its rendering)
	if (view.page != ui.page) {
		ui.phase = RENDER_CLEAR;	// Before rendering the next page, clear it and start from a blank page!
	}

	if (ST7789_GetState() == ST7789_STATE_IDLE) {
		switch (ui.phase) {
			case RENDER_IDLE:
				// If there is no new request, remain in Idle and do nothing
				if (!ui.refresh_pending) {
					break;
				}

				ui.refresh_pending = false;					// Consume the refresh request
				ui.phase = RENDER_PAGE;						// Start rendering the page
				break;

			case RENDER_CLEAR:
				ui.page = view.page;						// Update the current page (still not rendered, but I'm already working to render it by clearing the page)
				ui.phase = RENDER_PAGE;						// Start rendering the page!
				ST7789_Fill_Color(UI_BACKGROUND);	// Fill the Page with the Background color (so it is a clean slate for the next page Rendering)
				break;

			case RENDER_PAGE:
				break;

		}
	}

	// Every page maintains its own data, even when it is not visible
	// Keep permission while DMA is busy so the selected page retains its snapshot
	bool draw = (ui.phase == RENDER_PAGE);
	bool home_finished		= UI_Home_Process		(&view, draw);
	bool sensor_finished	= UI_Sensor_Process		(&view, draw);
	bool steering_finished	= UI_Steering_Process	(&view, draw);
	bool settings_finished	= UI_Settings_Process	(&view, draw);

	// When the page finishes, wait for the next refresh request
	if (home_finished || sensor_finished || steering_finished || settings_finished) {
		ui.phase = RENDER_IDLE;
	}
}


void UI_SetRefreshPeriod(uint16_t period_ms) {
	// TIM6 is initialize with CubeMX, in order to generate and internal clock frequency of
	// 10 kHz, by prescaling the main MCU clock with the PSC prescaler register
	// In practice, this timer can only count time multiples of 0.1ms

	// Check that the requested period in ms can be actually implemented by the timer,
	// without over or underflow!
	if (period_ms == 0 || period_ms > 6553) {
		Error_Handler();
		return;
	}

	// Stop the Timer and disabilitate its possibility to generate Interrupt
	HAL_TIM_Base_Stop_IT(&htim6);

	// Set the Autoreload ARR register (when the Timer counter reaches that value, it 
	// generates as interrupt and starts counting from 0 again)
	// Period_Interrupt [s] = (PSC + 1) * (ARR + 1) / TIM6_clock [Hz]
	// Counter frequency = TIM6_clock / (PSC + 1) = 10000 Hz (10 ticks/ms)
	// 	--> Period_Interrupt [ms] = (ARR + 1) / 10 -> ARR = period_ms * 10 - 1
	__HAL_TIM_SET_AUTORELOAD	(&htim6, (uint32_t)period_ms * 10 - 1);		// Set the autoreload value ARR
	__HAL_TIM_SET_COUNTER		(&htim6, 0);									// Reset the main Timer counter 
	__HAL_TIM_CLEAR_FLAG		(&htim6, TIM_FLAG_UPDATE);						// Clear the timer flag that indicates that autoreload happened
	HAL_NVIC_ClearPendingIRQ(TIM6_DAC_IRQn);						// Clear previous Interrupts generated by the Timer 

	// Start the Timer and enable its possibility to generate Interrupts
	HAL_TIM_Base_Start_IT(&htim6);

}


void UI_RequestRefreshISR(void) {
	ui.refresh_pending = true;
}

bool UI_NeedsProcess(void) {
	if (startup_phase != STARTUP_DONE) {
		if (ST7789_GetState() != ST7789_STATE_IDLE) {
			return false;
		}
		if (startup_phase == STARTUP_DISPLAY_TEST_HOLD) {
			return HAL_GetTick() - startup_display_test_tick >= STARTUP_DISPLAY_TEST_HOLD_MS;
		}
		if (startup_phase == STARTUP_STREAM) {
			return (startup_ready && (startup_background_read_pending || !startup_display_sending)) ||
					(startup_display_sending && ST7789_RGB666DMAFinished()) ||
					(startup_next_read_row == startup_row &&
					 startup_next_read_row < startup_layers[startup_layer_index].height);
		}
		if (startup_phase == STARTUP_WAIT) {
			return HAL_GetTick() - startup_tick >= startup_next_frame_ms;
		}
		return true;
	}
	return 	(ST7789_GetState() == ST7789_STATE_IDLE)			&&	// The ST7789 is free (it is possible to draw on display)
			((ui.phase != RENDER_IDLE) || (ui.refresh_pending));	// UI is not rendering anything OR a new render is requested
}
