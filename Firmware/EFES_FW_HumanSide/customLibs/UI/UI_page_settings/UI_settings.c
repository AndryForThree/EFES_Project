#include "UI_settings.h"
#include "UI_private.h"
#include "st7789.h"
#include <stdio.h>
#include <string.h>

// One bit per visible row inside the redraw mask
#define SETTINGS_ROWS_MASK	((1U << SETTINGS_VISIBLE_ITEMS) - 1U)

// Edit card centered between the settings list area and the drive mode footer
#define SETTINGS_EDIT_CARD_WIDTH	260U
#define SETTINGS_EDIT_CARD_HEIGHT	104U
#define SETTINGS_EDIT_CARD_X		((ST7789_WIDTH - SETTINGS_EDIT_CARD_WIDTH) / 2U)
#define SETTINGS_EDIT_CARD_Y		(SETTINGS_LIST_Y + (DRIVING_MODE_Y - SETTINGS_LIST_Y - SETTINGS_EDIT_CARD_HEIGHT) / 2U)
#define SETTINGS_EDIT_TITLE_Y		(SETTINGS_EDIT_CARD_Y + 10U)
#define SETTINGS_EDIT_VALUE_Y		(SETTINGS_EDIT_CARD_Y + 36U)
#define SETTINGS_EDIT_VALUE_FONT	FONT_RAJDHANI_SEMIBOLD_28
#define SETTINGS_EDIT_UNIT_FONT		FONT_INTER_MEDIUM_12
#define SETTINGS_EDIT_UNIT_GAP		5U
#define SETTINGS_EDIT_RANGE_Y		(SETTINGS_EDIT_CARD_Y + 72U)
#define SETTINGS_EDIT_RANGE_WIDTH	40U
#define SETTINGS_EDIT_RANGE_GAP		8U
#define SETTINGS_EDIT_BAR_X			(SETTINGS_EDIT_CARD_X + 16U + SETTINGS_EDIT_RANGE_WIDTH + SETTINGS_EDIT_RANGE_GAP)
#define SETTINGS_EDIT_BAR_WIDTH		(SETTINGS_EDIT_CARD_WIDTH - 2U * (16U + SETTINGS_EDIT_RANGE_WIDTH + SETTINGS_EDIT_RANGE_GAP))
#define SETTINGS_EDIT_BAR_Y			(SETTINGS_EDIT_RANGE_Y + 3U)
#define SETTINGS_EDIT_BAR_HEIGHT	6U
#define SETTINGS_EDIT_BAR_DOT_RADIUS	7U

typedef struct {
	App_View render_view;
	App_View drawn_view;
	bool rendering;
	bool first_frame;
	App_Page page;
	UI_Header header;
	UI_SliderConfig slider_config;
	UI_Slider slider;
	UI_DrivingMode driving_mode;
	UI_DeveloperMode developer_mode;
	bool developer_started;
	uint32_t render_started_at_ms;
	uint8_t step;
	uint8_t row;
	uint8_t row_step;
	uint8_t panel_step;
	uint8_t first_item;		// First item of the visible window
	uint8_t dirty_rows;		// Rows of the window to be redrawn, one bit each
	bool dirty_head;		// Breadcrumb and position counter
	bool dirty_list;		// At least one row must be redrawn
	bool clear_list;		// The list area must be cleared before the rows
	bool dirty_panel;		// The panel is drawn again from its frame
	bool dirty_value;		// Only the edited value and its slider are drawn again
	char text[96];
	char path[96];
} UI_SettingsContext;

static UI_SettingsContext settings;

static void FormatMenuPath(const App_Menu* menu) {
	settings.path[0] = '\0';
	while (menu != NULL) {
		const char* separator = "";
		if (settings.path[0] != '\0') {
			separator = " > ";
		}
		snprintf(settings.text, sizeof(settings.text), "%s%s", menu->title, separator);

		// Append only the part of the existing path that fits
		size_t prefix_length = strlen(settings.text);
		size_t path_length = strlen(settings.path);
		size_t available = sizeof(settings.text) - prefix_length - 1;
		if (path_length > available) {
			path_length = available;
		}
		memcpy(settings.text + prefix_length, settings.path, path_length);
		settings.text[prefix_length + path_length] = '\0';
		strcpy(settings.path, settings.text);
		menu = menu->parent;
	}
}

static ST7789_Result WritePanelLine(uint16_t y, const char *text, FontId font, uint16_t color)
{
	return ST7789_WriteTextField(24, y, 272, text, font,
		ST7789_TEXT_CENTER, color, UI_CARD_BACKGROUND);
}

static void FormatParameterNumber(const App_Parameter *parameter, int32_t value,
		char *text, size_t size)
{
	if (parameter->decimal_places == 0) {
		snprintf(text, size, "%ld", (long)value);
		return;
	}

	int32_t magnitude = value;
	if (magnitude < 0) {
		magnitude = -magnitude;
	}
	if (value < 0) {
		snprintf(text, size, "-%ld.%ld",
				(long)(magnitude / 10), (long)(magnitude % 10));
	} else {
		snprintf(text, size, "%ld.%ld",
				(long)(magnitude / 10), (long)(magnitude % 10));
	}
}

static void FormatParameterValue(const App_Parameter *parameter, int32_t value, char *text, size_t size)
{
	// A parameter spanning 0..1 with step 1 is shown as ON/OFF
	if (	(parameter->minimum == 0)		&&
			(parameter->maximum == 1)		&&
			(parameter->step == 1)) {
		if (value != 0) {
			strcpy(text, "ON");
		} else {
			strcpy(text, "OFF");
		}
		return;
	}

	char number[24];
	FormatParameterNumber(parameter, value, number, sizeof(number));
	if (parameter->unit[0] == '\0') {
		snprintf(text, size, "%s", number);
	} else {
		snprintf(text, size, "%s %s", number, parameter->unit);
	}
}

// Value shown at the right of a row
static void FormatRowValue(const App_MenuItem *item, char *text, size_t size)
{
	text[0] = '\0';
	if (item->type == APP_ITEM_PARAMETER) {
		FormatParameterValue(item->parameter, *item->parameter->value, text, size);
	} else if (item->type == APP_ITEM_SUBMENU) {
		// A submenu holding a single parameter shows its value
		const App_Menu *submenu = item->submenu;
		if (	(submenu->item_count == 1)					&&
				(submenu->items[0].type == APP_ITEM_PARAMETER)) {
			const App_Parameter *parameter = submenu->items[0].parameter;
			FormatParameterValue(parameter, *parameter->value, text, size);
		} else {
			strcpy(text, ">");
		}
	} else if (item->action != NULL) {
		strcpy(text, "RUN");
	}
}

// Draw one row of the window, one drawing call for each invocation
static bool ProcessRow(const App_View *view, uint8_t slot)
{
	uint8_t index = settings.first_item + slot;
	if (index >= view->menu->item_count) {
		settings.row_step = 0;
		return true;
	}

	const App_MenuItem *item = &view->menu->items[index];
	bool selected = index == view->selected_item;
	uint16_t background = UI_CARD_BACKGROUND;
	uint16_t border = UI_BORDER_COLOR;
	uint16_t value_color = UI_MUTED_COLOR;
	if (selected) {
		background = UI_SELECTION_COLOR;
		border = UI_ACCENT_COLOR;
		value_color = UI_ACCENT_COLOR;
	}
	uint16_t y = SETTINGS_LIST_Y + slot * SETTINGS_ROW_HEIGHT;
	ST7789_Result result = ST7789_OK;

	switch (settings.row_step) {
		case 0:
			result = ST7789_DrawRoundedRectangle(12, y, SETTINGS_LIST_WIDTH, SETTINGS_ROW_HEIGHT_PX, 5,
				border, background, UI_BACKGROUND);
			break;
		case 1:
			if (selected) {
				result = ST7789_DrawFilledRectangle(13, y + 7, 3, 13, UI_ACCENT_COLOR);
			}
			break;
		case 2: {
			const char *label = item->label;
			if (item->type == APP_ITEM_SUBMENU) {
				label = item->submenu->title;
			}
			result = ST7789_WriteTextField(24, y + 6, 190, label,
				FONT_INTER_MEDIUM_12, ST7789_TEXT_LEFT, UI_TEXT_COLOR, background);
			break;
		}
		case 3:
			FormatRowValue(item, settings.text, sizeof(settings.text));
			result = ST7789_WriteTextField(222, y + 8, 74, settings.text,
				FONT_INTER_MEDIUM_10, ST7789_TEXT_RIGHT, value_color, background);
			break;
		default:
			settings.row_step = 0;
			return true;
	}

	if (result == ST7789_OK) {
		settings.row_step++;
	}
	return false;
}

// Compare the snapshot with the drawn state and mark only what changed
static void PrepareDirty(void)
{
	const App_View *view = &settings.render_view;
	const App_View *old = &settings.drawn_view;
	bool first = settings.first_frame;
	bool list = view->menu_mode == APP_MENU_LIST;
	bool old_list = old->menu_mode == APP_MENU_LIST;
	bool menu_changed = view->menu != old->menu;

	settings.first_item = view->selected_item / SETTINGS_VISIBLE_ITEMS * SETTINGS_VISIBLE_ITEMS;
	settings.step = 0;
	settings.row = 0;
	settings.row_step = 0;
	settings.panel_step = 0;
	settings.dirty_head = false;
	settings.dirty_list = false;
	settings.clear_list = false;
	settings.dirty_rows = 0;
	settings.dirty_panel = false;
	settings.dirty_value = false;

	if (	first										||
			menu_changed								||
			(view->menu_mode != old->menu_mode)) {
		settings.dirty_head = true;
	}

	if (list) {
		uint8_t old_first = old->selected_item / SETTINGS_VISIBLE_ITEMS * SETTINGS_VISIBLE_ITEMS;

		if (first || menu_changed || !old_list) {
			settings.dirty_list = true;
			settings.dirty_rows = SETTINGS_ROWS_MASK;
			// The list area is already clean when the page is entered
			settings.clear_list = !first;
		} else if (view->selected_item != old->selected_item) {
			settings.dirty_list = true;
			settings.dirty_head = true;
			if (settings.first_item != old_first) {
				settings.dirty_rows = SETTINGS_ROWS_MASK;
				settings.clear_list = true;
			} else {
				settings.dirty_rows = (1U << (old->selected_item - settings.first_item)) |
									  (1U << (view->selected_item - settings.first_item));
			}
		}
	} else {
		if (	first											||
				menu_changed									||
				old_list										||
				(view->menu_mode != old->menu_mode)				||
				(view->selected_item != old->selected_item)) {
			settings.dirty_panel = true;
		} else if (	(view->edit_value != old->edit_value)			&&
					(view->menu_mode == APP_MENU_EDIT)) {
			settings.dirty_value = true;
		} else if (view->confirm_ok != old->confirm_ok) {
			settings.dirty_panel = true;
		}
		if (old_list && !first) {
			settings.clear_list = true;
		}
	}
}

// Draw the panel for closed menu and confirmation, one drawing call for each invocation
static bool ProcessPanel(const App_View *view)
{
	const App_Menu *menu = view->menu;
	const App_MenuItem *item = &menu->items[view->selected_item];

	while (true) {
		ST7789_Result result = ST7789_OK;
		switch (settings.panel_step) {
			case 0:
				result = ST7789_DrawRoundedRectangle(12, SETTINGS_LIST_Y, SETTINGS_LIST_WIDTH,
					SETTINGS_LIST_HEIGHT, 6, UI_BORDER_COLOR, UI_CARD_BACKGROUND, UI_BACKGROUND);
				break;
			case 1: {
				const char *title = menu->title;
				if (	view->menu_mode == APP_MENU_CONFIRM	||
						view->menu_mode == APP_MENU_MESSAGE) {
					title = item->label;
				}
				result = WritePanelLine(65, title, FONT_INTER_BOLD_14, UI_ACCENT_COLOR);
				break;
			}
			case 2:
				result = ST7789_DrawFilledRectangle(24, 90, 272, 1, UI_BORDER_COLOR);
				break;
			case 3:
				if (view->menu_mode == APP_MENU_CONFIRM) {
					result = WritePanelLine(105, "Start this procedure?",
						FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
				} else if (view->menu_mode == APP_MENU_MESSAGE) {
					result = WritePanelLine(105, view->menu_message,
						FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
				} else {
					result = WritePanelLine(108, "Press OK to open the menu",
						FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
				}
				break;
			case 4:
				if (view->menu_mode == APP_MENU_CONFIRM) {
					uint16_t background = UI_CARD_BACKGROUND;
					uint16_t color = UI_BORDER_COLOR;
					if (!view->confirm_ok) {
						background = UI_SELECTION_COLOR;
						color = UI_ACCENT_COLOR;
					}
					result = ST7789_DrawRoundedRectangle(28, 145, 124, 30, 5,
						color, background, UI_CARD_BACKGROUND);
				} else if (view->menu_mode == APP_MENU_MESSAGE) {
					result = ST7789_DrawRoundedRectangle(98, 145, 124, 30, 5,
						UI_ACCENT_COLOR, UI_SELECTION_COLOR, UI_CARD_BACKGROUND);
				} else {
					settings.panel_step++;
					continue;
				}
				break;
			case 5:
				if (view->menu_mode == APP_MENU_CONFIRM) {
					uint16_t background = UI_CARD_BACKGROUND;
					uint16_t color = UI_MUTED_COLOR;
					if (!view->confirm_ok) {
						background = UI_SELECTION_COLOR;
						color = UI_TEXT_COLOR;
					}
					result = ST7789_WriteTextField(36, 152, 108, "CANCEL", FONT_INTER_MEDIUM_12,
						ST7789_TEXT_CENTER, color, background);
				} else if (view->menu_mode == APP_MENU_MESSAGE) {
					result = ST7789_WriteTextField(106, 152, 108, "OK", FONT_INTER_MEDIUM_12,
						ST7789_TEXT_CENTER, UI_TEXT_COLOR, UI_SELECTION_COLOR);
				} else {
					settings.panel_step++;
					continue;
				}
				break;
			case 6:
				if (view->menu_mode == APP_MENU_CONFIRM) {
					uint16_t background = UI_CARD_BACKGROUND;
					uint16_t color = UI_BORDER_COLOR;
					if (view->confirm_ok) {
						background = UI_SELECTION_COLOR;
						color = UI_ACCENT_COLOR;
					}
					result = ST7789_DrawRoundedRectangle(168, 145, 124, 30, 5,
						color, background, UI_CARD_BACKGROUND);
				} else if (view->menu_mode == APP_MENU_MESSAGE) {
					settings.panel_step++;
					continue;
				} else {
					settings.panel_step++;
					continue;
				}
				break;
			case 7:
				if (view->menu_mode == APP_MENU_CONFIRM) {
					uint16_t background = UI_CARD_BACKGROUND;
					uint16_t color = UI_MUTED_COLOR;
					if (view->confirm_ok) {
						background = UI_SELECTION_COLOR;
						color = UI_TEXT_COLOR;
					}
					result = ST7789_WriteTextField(176, 152, 108, "OK", FONT_INTER_MEDIUM_12,
						ST7789_TEXT_CENTER, color, background);
				} else {
					settings.panel_step++;
					continue;
				}
				break;
			default:
				return true;
		}
		if (result == ST7789_OK) {
			settings.panel_step++;
		}
		return false;
	}
}

static uint16_t EditValueLayout(const App_Parameter *parameter, int32_t value,
		char *number, size_t number_size, uint16_t *number_x, uint16_t *unit_x)
{
	FormatParameterNumber(parameter, value, number, number_size);
	ST7789_TextSize number_metrics;
	ST7789_MeasureText(number, SETTINGS_EDIT_VALUE_FONT, &number_metrics);
	ST7789_TextSize unit_metrics = {0};
	if (parameter->unit[0] != '\0') {
		ST7789_MeasureText(parameter->unit, SETTINGS_EDIT_UNIT_FONT, &unit_metrics);
	}
	uint32_t total_width = number_metrics.width;
	if (parameter->unit[0] != '\0') {
		total_width += SETTINGS_EDIT_UNIT_GAP + unit_metrics.width;
	}
	uint16_t start_x = (uint16_t)((ST7789_WIDTH - total_width) / 2U);
	*number_x = start_x;
	*unit_x = (uint16_t)(start_x + number_metrics.width + SETTINGS_EDIT_UNIT_GAP);
	return (uint16_t)total_width;
}

static void PrepareEditSlider(const App_Parameter *parameter)
{
	settings.slider_config = (UI_SliderConfig){
		.x = SETTINGS_EDIT_BAR_X,
		.y = SETTINGS_EDIT_BAR_Y,
		.width = SETTINGS_EDIT_BAR_WIDTH,
		.height = SETTINGS_EDIT_BAR_HEIGHT,
		.thumb_radius = SETTINGS_EDIT_BAR_DOT_RADIUS,
		.minimum = parameter->minimum,
		.maximum = parameter->maximum,
		.color_track = UI_TRACK_COLOR,
		.color_thumb = UI_ACCENT_COLOR,
		.color_background = UI_CARD_BACKGROUND
	};
	UI_Slider_init(&settings.slider, &settings.slider_config);
}

// Draw the centered edit card with value, unit and range bar
static bool ProcessEditPanel(const App_View *view)
{
	const App_Menu *menu = view->menu;
	const App_MenuItem *item = &menu->items[view->selected_item];
	const App_Parameter *parameter = item->parameter;

	while (true) {
		ST7789_Result result = ST7789_OK;
		switch (settings.panel_step) {
			case 0:
				result = ST7789_DrawRoundedRectangle(SETTINGS_EDIT_CARD_X, SETTINGS_EDIT_CARD_Y,
					SETTINGS_EDIT_CARD_WIDTH, SETTINGS_EDIT_CARD_HEIGHT, 6,
					UI_BORDER_COLOR, UI_CARD_BACKGROUND, UI_BACKGROUND);
				break;
			case 1:
				result = ST7789_WriteTextField(SETTINGS_EDIT_CARD_X + 8U, SETTINGS_EDIT_TITLE_Y,
					SETTINGS_EDIT_CARD_WIDTH - 16U, item->label, FONT_INTER_BOLD_14,
					ST7789_TEXT_CENTER, UI_ACCENT_COLOR, UI_CARD_BACKGROUND);
				break;
			case 2: {
				char number[24];
				uint16_t number_x;
				uint16_t unit_x;
				EditValueLayout(parameter, view->edit_value, number, sizeof(number),
					&number_x, &unit_x);
				result = ST7789_WriteString(number_x, SETTINGS_EDIT_VALUE_Y, number,
					SETTINGS_EDIT_VALUE_FONT, UI_TEXT_COLOR, UI_CARD_BACKGROUND);
				break;
			}
			case 3: {
				if (parameter->unit[0] == '\0') {
					settings.panel_step++;
					continue;
				}
				char number[24];
				uint16_t number_x;
				uint16_t unit_x;
				EditValueLayout(parameter, view->edit_value, number, sizeof(number),
					&number_x, &unit_x);
				uint16_t unit_y = SETTINGS_EDIT_VALUE_Y +
						Fonts[SETTINGS_EDIT_VALUE_FONT].height -
						Fonts[SETTINGS_EDIT_UNIT_FONT].height;
				result = ST7789_WriteString(unit_x, unit_y, parameter->unit,
					SETTINGS_EDIT_UNIT_FONT, UI_ACCENT_COLOR, UI_CARD_BACKGROUND);
				break;
			}
			case 4:
				if (!UI_Slider_render(&settings.slider)) {
					return false;
				}
				settings.panel_step++;
				continue;
			case 5: {
				char number[24];
				FormatParameterNumber(parameter, parameter->minimum, number, sizeof(number));
				result = ST7789_WriteTextField(SETTINGS_EDIT_CARD_X + 16U, SETTINGS_EDIT_RANGE_Y,
					SETTINGS_EDIT_RANGE_WIDTH, number, FONT_INTER_MEDIUM_10,
					ST7789_TEXT_RIGHT, UI_MUTED_COLOR, UI_CARD_BACKGROUND);
				break;
			}
			case 6: {
				char number[24];
				FormatParameterNumber(parameter, parameter->maximum, number, sizeof(number));
				uint16_t x = SETTINGS_EDIT_BAR_X + SETTINGS_EDIT_BAR_WIDTH +
						SETTINGS_EDIT_RANGE_GAP;
				result = ST7789_WriteTextField(x, SETTINGS_EDIT_RANGE_Y,
					SETTINGS_EDIT_RANGE_WIDTH, number, FONT_INTER_MEDIUM_10,
					ST7789_TEXT_LEFT, UI_MUTED_COLOR, UI_CARD_BACKGROUND);
				break;
			}
			default:
				return true;
		}
		if (result == ST7789_OK) {
			settings.panel_step++;
		}
		return false;
	}
}

// Update only the value block and the slider when the edited value changes
static bool ProcessEditValue(const App_View *view)
{
	const App_Menu *menu = view->menu;
	const App_MenuItem *item = &menu->items[view->selected_item];
	const App_Parameter *parameter = item->parameter;

	while (true) {
		ST7789_Result result = ST7789_OK;
		switch (settings.panel_step) {
			case 0: {
				char number[24];
				uint16_t number_x;
				uint16_t unit_x;
				uint16_t width = EditValueLayout(parameter, settings.drawn_view.edit_value,
					number, sizeof(number), &number_x, &unit_x);
				result = ST7789_DrawFilledRectangle(number_x, SETTINGS_EDIT_VALUE_Y, width,
					Fonts[SETTINGS_EDIT_VALUE_FONT].height, UI_CARD_BACKGROUND);
				break;
			}
			case 1: {
				char number[24];
				uint16_t number_x;
				uint16_t unit_x;
				EditValueLayout(parameter, view->edit_value, number, sizeof(number),
					&number_x, &unit_x);
				result = ST7789_WriteString(number_x, SETTINGS_EDIT_VALUE_Y, number,
					SETTINGS_EDIT_VALUE_FONT, UI_TEXT_COLOR, UI_CARD_BACKGROUND);
				break;
			}
			case 2: {
				if (parameter->unit[0] == '\0') {
					settings.panel_step++;
					continue;
				}
				char number[24];
				uint16_t number_x;
				uint16_t unit_x;
				EditValueLayout(parameter, view->edit_value, number, sizeof(number),
					&number_x, &unit_x);
				uint16_t unit_y = SETTINGS_EDIT_VALUE_Y +
						Fonts[SETTINGS_EDIT_VALUE_FONT].height -
						Fonts[SETTINGS_EDIT_UNIT_FONT].height;
				result = ST7789_WriteString(unit_x, unit_y, parameter->unit,
					SETTINGS_EDIT_UNIT_FONT, UI_ACCENT_COLOR, UI_CARD_BACKGROUND);
				break;
			}
			case 3:
				if (!UI_Slider_render(&settings.slider)) {
					return false;
				}
				settings.panel_step++;
				continue;
			default:
				return true;
		}
		if (result == ST7789_OK) {
			settings.panel_step++;
		}
		return false;
	}
}

void UI_Settings_Init(App_Page page)
{
	settings = (UI_SettingsContext){0};
	settings.page = page;
	settings.first_frame = true;
}

static void PrepareRender(void)
{
	UI_Header_startUpdate(&settings.header, settings.page, "SETTINGS");
	settings.rendering = false;
	settings.first_frame = true;
	settings.step = 0;
	settings.row = 0;
	settings.row_step = 0;
}

static bool FinishRender(const App_View *view)
{
	if (!UI_DrivingMode_render(&settings.driving_mode)) {
		return false;
	}

	if (view->settings->developer_mode) {
		if (!settings.developer_started) {
			uint32_t elapsed_ms = HAL_GetTick() - settings.render_started_at_ms;
			UI_DeveloperMode_startRendering(&settings.developer_mode, elapsed_ms,
				settings.first_frame || !settings.drawn_view.settings->developer_mode);
			settings.developer_started = true;
		}
		if (!UI_DeveloperMode_render(&settings.developer_mode)) {
			return false;
		}
	}

	settings.drawn_view = *view;
	settings.first_frame = false;
	settings.step = 0;
	settings.rendering = false;
	return true;
}

// =========================================================================
// ------------------------ STEERING CALIBRATION SCREEN --------------------
// =========================================================================

#define CALIB_ANIM_MS 100

typedef struct {
	bool					active;
	bool					entering;
	bool					header_started;
	bool					rendering;
	bool					wheel_only;
	uint8_t					step;
	SteeringSensor_CalibState	state;
	SteeringSensor_Failure	failure;
	bool					retry_selected;
	SteeringSensor_CalibState	drawn_state;
	SteeringSensor_Failure	drawn_failure;
	bool					drawn_retry_selected;
	bool					started_sweep;
	uint32_t				sweep_started_ms;
	int16_t					angle_deci_deg;
	int16_t					drawn_angle_deci_deg;
	uint32_t				last_wheel_ms;
	char					time_text[24];
} UI_CalibContext;

static UI_CalibContext calib_ui;

static int8_t CalibPhase(SteeringSensor_CalibState state) {
	switch (state) {
		case STEERING_SENSOR_WAIT_ZERO:
		case STEERING_SENSOR_CAPTURE_ZERO:
			return 0;
		case STEERING_SENSOR_WAIT_LEFT_STOP:
		case STEERING_SENSOR_WAIT_SWEEP_START:
		case STEERING_SENSOR_SWEEP:
		case STEERING_SENSOR_ANALYSING:
			return 1;
		default:
			return -1;
	}
}

static int8_t CalibArrow(SteeringSensor_CalibState state) {
	if (	state == STEERING_SENSOR_WAIT_LEFT_STOP	||
			state == STEERING_SENSOR_WAIT_SWEEP_START) {
		return -1;
	}
	if (state == STEERING_SENSOR_SWEEP) {
		return 1;
	}
	return 0;
}

static int16_t CalibSweepAngle(uint32_t elapsed_ms) {
	if (elapsed_ms >= STEERING_SENSOR_MAX_SWEEP_MS) {
		return 450;
	}
	return (int16_t)(-450 + (int32_t)(900U * elapsed_ms / STEERING_SENSOR_MAX_SWEEP_MS));
}

static int16_t CalibWheelAngle(SteeringSensor_CalibState state) {
	switch (state) {
		case STEERING_SENSOR_WAIT_ZERO:
		case STEERING_SENSOR_CAPTURE_ZERO:
			return 0;
		case STEERING_SENSOR_WAIT_LEFT_STOP:
		case STEERING_SENSOR_WAIT_SWEEP_START:
			return -450;
		case STEERING_SENSOR_SWEEP:
			return CalibSweepAngle(HAL_GetTick() - calib_ui.sweep_started_ms);
		default:
			return 450;
	}
}

static const char* CalibFailureText(SteeringSensor_Failure failure) {
	switch (failure) {
		case STEERING_SENSOR_FAILURE_TOO_FEW_SAMPLES:
			return "Too few samples";
		case STEERING_SENSOR_FAILURE_JUMP_TOO_LARGE:
			return "Jump too large";
		case STEERING_SENSOR_FAILURE_FIT_INVALID:
			return "Fit invalid";
		case STEERING_SENSOR_FAILURE_SWEEP_TIMEOUT:
			return "Sweep time expired";
		default:
			return "";
	}
}

static const char* CalibLine(uint8_t index, FontId* font, uint16_t* color) {
	*font = FONT_INTER_MEDIUM_12;
	*color = UI_TEXT_COLOR;

	switch (calib_ui.state) {
		case STEERING_SENSOR_WAIT_ZERO:
			if (index == 0) {
				return "Insert the zero pin";
			} else if (index == 1) {
				return "Press OK to confirm";
			}
			return NULL;
		case STEERING_SENSOR_CAPTURE_ZERO:
			if (index == 0) {
				return "Reading zero...";
			}
			return NULL;
		case STEERING_SENSOR_WAIT_LEFT_STOP:
			if (index == 0) {
				return "Move to left stop";
			} else if (index == 1) {
				return "Press OK to confirm";
			}
			return NULL;
		case STEERING_SENSOR_WAIT_SWEEP_START:
			if (index == 0) {
				return "Please wait";
			}
			return NULL;
		case STEERING_SENSOR_SWEEP:
			if (index == 0) {
				return "Turn slowly right";
			} else if (index == 1) {
				return "to the stop";
			} else if (index == 2) {
				snprintf(calib_ui.time_text, sizeof(calib_ui.time_text),
					"within %u.%u s",
					(unsigned)(STEERING_SENSOR_MAX_SWEEP_MS / 1000),
					(unsigned)((STEERING_SENSOR_MAX_SWEEP_MS % 1000) / 100));
				return calib_ui.time_text;
			} else if (index == 3) {
				return "Press OK at the stop";
			}
			return NULL;
		case STEERING_SENSOR_ANALYSING:
			if (index == 0) {
				return "Analysing positions";
			} else if (index == 1) {
				return "Please wait";
			}
			return NULL;
		case STEERING_SENSOR_CALIB_READY:
			*font = FONT_INTER_BOLD_14;
			*color = UI_OK_COLOR;
			if (index == 0) {
				return "Calibration";
			} else if (index == 1) {
				return "Complete";
			}
			return NULL;
		case STEERING_SENSOR_CALIB_FAILED:
			if (index == 0) {
				*font = FONT_INTER_BOLD_14;
				*color = UI_ERROR_COLOR;
				return "Calibration";
			} else if (index == 1) {
				*font = FONT_INTER_BOLD_14;
				*color = UI_ERROR_COLOR;
				return "Failed";
			} else if (index == 2) {
				*font = FONT_INTER_MEDIUM_10;
				return CalibFailureText(calib_ui.failure);
			}
			return NULL;
		default:
			return NULL;
	}
}

static const char* CalibHint(void) {
	switch (calib_ui.state) {
		case STEERING_SENSOR_WAIT_ZERO:
		case STEERING_SENSOR_WAIT_LEFT_STOP:
		case STEERING_SENSOR_SWEEP:
			return "OK: Confirm";
		case STEERING_SENSOR_CAPTURE_ZERO:
		case STEERING_SENSOR_WAIT_SWEEP_START:
		case STEERING_SENSOR_ANALYSING:
			return "Please wait";
		default:
			return "";
	}
}

static void CalibOptionColors(uint8_t index, uint16_t* fill, uint16_t* border,
		uint16_t* text_color) {
	bool selected = true;
	if (calib_ui.state == STEERING_SENSOR_CALIB_FAILED) {
		if (index == 0) {
			selected = !calib_ui.retry_selected;
		} else {
			selected = calib_ui.retry_selected;
		}
	}

	if (selected) {
		*fill = UI_SELECTION_COLOR;
		*border = UI_ACCENT_COLOR;
		*text_color = UI_TEXT_COLOR;
	} else {
		*fill = UI_CARD_BACKGROUND;
		*border = UI_BORDER_COLOR;
		*text_color = UI_MUTED_COLOR;
	}
}

static uint16_t CalibOptionX(uint8_t index) {
	if (calib_ui.state == STEERING_SENSOR_CALIB_READY) {
		return 100;
	}
	if (index == 0) {
		return 32;
	}
	return 168;
}

static void CalibStartRender(const App_View* view) {
	calib_ui.state = view->steering_calib;
	calib_ui.failure = view->steering_calib_failure;
	calib_ui.retry_selected = view->steering_calib_retry;

	if (!calib_ui.active) {
		calib_ui.active = true;
		calib_ui.entering = true;
		calib_ui.header_started = false;
		calib_ui.started_sweep = false;
	}
	if (	calib_ui.state == STEERING_SENSOR_SWEEP	&&
			!calib_ui.started_sweep) {
		calib_ui.sweep_started_ms = HAL_GetTick();
		calib_ui.started_sweep = true;
	} else if (calib_ui.state != STEERING_SENSOR_SWEEP) {
		calib_ui.started_sweep = false;
	}

	calib_ui.rendering = true;
	calib_ui.wheel_only = false;
	calib_ui.step = 0;
}

static bool CalibRenderStep(void) {
	if (calib_ui.wheel_only) {
		if (calib_ui.step == 0) {
			ST7789_DrawSteeringWheel(14, 60, 124, calib_ui.angle_deci_deg,
				UI_TEXT_COLOR, UI_ACCENT_COLOR, UI_BACKGROUND);
			calib_ui.step++;
			return false;
		}
		calib_ui.drawn_angle_deci_deg = calib_ui.angle_deci_deg;
		calib_ui.last_wheel_ms = HAL_GetTick();
		calib_ui.rendering = false;
		calib_ui.wheel_only = false;
		return true;
	}

	const bool result =	calib_ui.state == STEERING_SENSOR_CALIB_READY	||
						calib_ui.state == STEERING_SENSOR_CALIB_FAILED;

	while (true) {
		switch (calib_ui.step) {
			case 0:
				calib_ui.step++;
				if (calib_ui.entering) {
					calib_ui.entering = false;
					ST7789_Fill(0, HEADER_HEIGHT, ST7789_WIDTH - 1, ST7789_HEIGHT - 1, UI_BACKGROUND);
					return false;
				}
				continue;
			case 1:
				ST7789_DrawFilledRectangle(146, 58, 166, 130, UI_BACKGROUND);
				calib_ui.step++;
				return false;
			case 2: {
				const uint8_t phase = CalibPhase(calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t border = UI_BORDER_COLOR;
				if (phase == 0) {
					fill = UI_SELECTION_COLOR;
					border = UI_ACCENT_COLOR;
				}
				ST7789_DrawRoundedRectangle(8, 27, 150, 28, 5, border, fill, UI_BACKGROUND);
				calib_ui.step++;
				return false;
			}
			case 3: {
				const uint8_t phase = CalibPhase(calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t color = UI_MUTED_COLOR;
				if (phase == 0) {
					fill = UI_SELECTION_COLOR;
					color = UI_TEXT_COLOR;
				}
				ST7789_WriteTextField(12, 33, 142, "ZERO", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color, fill);
				calib_ui.step++;
				return false;
			}
			case 4: {
				const uint8_t phase = CalibPhase(calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t border = UI_BORDER_COLOR;
				if (phase == 1) {
					fill = UI_SELECTION_COLOR;
					border = UI_ACCENT_COLOR;
				}
				ST7789_DrawRoundedRectangle(162, 27, 150, 28, 5, border, fill, UI_BACKGROUND);
				calib_ui.step++;
				return false;
			}
			case 5: {
				const uint8_t phase = CalibPhase(calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t color = UI_MUTED_COLOR;
				if (phase == 1) {
					fill = UI_SELECTION_COLOR;
					color = UI_TEXT_COLOR;
				}
				ST7789_WriteTextField(166, 33, 142, "POSITION SWEEP", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color, fill);
				calib_ui.step++;
				return false;
			}
			case 6:
				calib_ui.angle_deci_deg = CalibWheelAngle(calib_ui.state);
				ST7789_DrawSteeringWheel(14, 60, 124, calib_ui.angle_deci_deg,
					UI_TEXT_COLOR, UI_ACCENT_COLOR, UI_BACKGROUND);
				calib_ui.step++;
				return false;
			case 7:
				ST7789_DrawFilledRectangle(48, 186, 56, 11, UI_BACKGROUND);
				calib_ui.step++;
				return false;
			case 8: {
				const int8_t arrow = CalibArrow(calib_ui.state);
				if (arrow == 0) {
					calib_ui.step++;
					continue;
				}
				if (arrow < 0) {
					ST7789_DrawFilledRectangle(60, 189, 44, 3, UI_ACCENT_COLOR);
				} else {
					ST7789_DrawFilledRectangle(48, 189, 42, 3, UI_ACCENT_COLOR);
				}
				calib_ui.step++;
				return false;
			}
			case 9: {
				const int8_t arrow = CalibArrow(calib_ui.state);
				if (arrow == 0) {
					calib_ui.step++;
					continue;
				}
				if (arrow < 0) {
					ST7789_DrawFilledTriangle(48, 191, 62, 186, 62, 196, UI_ACCENT_COLOR);
				} else {
					ST7789_DrawFilledTriangle(103, 191, 89, 186, 89, 196, UI_ACCENT_COLOR);
				}
				calib_ui.step++;
				return false;
			}
			case 10:
			case 11:
			case 12:
			case 13: {
				static const uint16_t line_y[] = {68, 88, 108, 128};
				const uint8_t index = calib_ui.step - 10;
				FontId font;
				uint16_t color;
				const char* line = CalibLine(index, &font, &color);
				calib_ui.step++;
				if (line == NULL) {
					continue;
				}
				ST7789_WriteTextField(150, line_y[index], 162, line, font, ST7789_TEXT_LEFT,
					color, UI_BACKGROUND);
				return false;
			}
			case 14:
				ST7789_DrawFilledRectangle(0, 198, 320, 42, UI_BACKGROUND);
				calib_ui.step++;
				return false;
			case 15:
				if (!result) {
					ST7789_WriteTextField(24, 208, 272, CalibHint(), FONT_INTER_MEDIUM_10,
						ST7789_TEXT_CENTER, UI_MUTED_COLOR, UI_BACKGROUND);
					calib_ui.step++;
					return false;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					CalibOptionColors(0, &fill, &border, &text_color);
					ST7789_DrawRoundedRectangle(CalibOptionX(0), 202, 120, 28, 5,
						border, fill, UI_BACKGROUND);
				}
				calib_ui.step++;
				return false;
			case 16:
				if (!result) {
					calib_ui.step++;
					continue;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					CalibOptionColors(0, &fill, &border, &text_color);
					ST7789_WriteTextField(CalibOptionX(0) + 4, 208, 112, "Exit",
						FONT_INTER_MEDIUM_12, ST7789_TEXT_CENTER, text_color, fill);
				}
				calib_ui.step++;
				return false;
			case 17:
				if (calib_ui.state != STEERING_SENSOR_CALIB_FAILED) {
					calib_ui.step++;
					continue;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					CalibOptionColors(1, &fill, &border, &text_color);
					ST7789_DrawRoundedRectangle(CalibOptionX(1), 202, 120, 28, 5,
						border, fill, UI_BACKGROUND);
				}
				calib_ui.step++;
				return false;
			case 18:
				if (calib_ui.state != STEERING_SENSOR_CALIB_FAILED) {
					calib_ui.step++;
					continue;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					CalibOptionColors(1, &fill, &border, &text_color);
					ST7789_WriteTextField(CalibOptionX(1) + 4, 208, 112, "Retry",
						FONT_INTER_MEDIUM_12, ST7789_TEXT_CENTER, text_color, fill);
				}
				calib_ui.step++;
				return false;
			default:
				calib_ui.drawn_state = calib_ui.state;
				calib_ui.drawn_failure = calib_ui.failure;
				calib_ui.drawn_retry_selected = calib_ui.retry_selected;
				calib_ui.drawn_angle_deci_deg = calib_ui.angle_deci_deg;
				calib_ui.last_wheel_ms = HAL_GetTick();
				calib_ui.rendering = false;
				return true;
		}
	}
}

static bool CalibProcess(const App_View* view) {
	const bool changed =	!calib_ui.active											||
							view->steering_calib != calib_ui.drawn_state		||
							view->steering_calib_failure != calib_ui.drawn_failure	||
							view->steering_calib_retry != calib_ui.drawn_retry_selected;
	if (changed && !calib_ui.rendering) {
		CalibStartRender(view);
	}
	if (calib_ui.rendering) {
		return CalibRenderStep();
	}
	if (calib_ui.drawn_state == STEERING_SENSOR_SWEEP) {
		const uint32_t now = HAL_GetTick();
		const int16_t angle = CalibSweepAngle(now - calib_ui.sweep_started_ms);
		if (	angle != calib_ui.drawn_angle_deci_deg	&&
				now - calib_ui.last_wheel_ms >= CALIB_ANIM_MS) {
			calib_ui.angle_deci_deg = angle;
			calib_ui.wheel_only = true;
			calib_ui.rendering = true;
			calib_ui.step = 0;
			return CalibRenderStep();
		}
	}
	return true;
}

// =========================================================================
// ------------------------ ACTUATOR CALIBRATION SCREEN --------------------
// =========================================================================

#define ACTUATOR_CALIB_SLIDER_X			30U
#define ACTUATOR_CALIB_SLIDER_Y			168U
#define ACTUATOR_CALIB_SLIDER_WIDTH		260U
#define ACTUATOR_CALIB_SLIDER_HEIGHT		8U
#define ACTUATOR_CALIB_SLIDER_RADIUS		8U

#define ACTUATOR_CALIB_STEP_SLIDER_X		16U
#define ACTUATOR_CALIB_STEP_SLIDER_Y		146U
#define ACTUATOR_CALIB_STEP_SLIDER_WIDTH	288U
#define ACTUATOR_CALIB_STEP_SLIDER_HEIGHT	8U
#define ACTUATOR_CALIB_STEP_SLIDER_RADIUS	8U

static const UI_SliderConfig actuator_calib_step_slider_config = {
	.x = ACTUATOR_CALIB_STEP_SLIDER_X,
	.y = ACTUATOR_CALIB_STEP_SLIDER_Y,
	.width = ACTUATOR_CALIB_STEP_SLIDER_WIDTH,
	.height = ACTUATOR_CALIB_STEP_SLIDER_HEIGHT,
	.thumb_radius = ACTUATOR_CALIB_STEP_SLIDER_RADIUS,
	.minimum = APP_CALIB_STEP_START_MIN,
	.maximum = APP_CALIB_STEP_START_MAX,
	.color_track = UI_TRACK_COLOR,
	.color_thumb = UI_ACCENT_COLOR,
	.color_background = UI_BACKGROUND
};

static const UI_SliderConfig actuator_calib_slider_config = {
	.x = ACTUATOR_CALIB_SLIDER_X,
	.y = ACTUATOR_CALIB_SLIDER_Y,
	.width = ACTUATOR_CALIB_SLIDER_WIDTH,
	.height = ACTUATOR_CALIB_SLIDER_HEIGHT,
	.thumb_radius = ACTUATOR_CALIB_SLIDER_RADIUS,
	.minimum = 0,
	.maximum = ACTUATOR_CALIB_ADC_MAX,
	.color_track = UI_TRACK_COLOR,
	.color_thumb = UI_ACCENT_COLOR,
	.color_background = UI_BACKGROUND
};

typedef struct {
	bool					active;
	bool					entering;
	bool					header_started;
	bool					rendering;
	bool					slider_updating;
	bool					redraw_slider;
	uint8_t					step;
	ActuatorCalib_State		state;
	ActuatorCalib_Failure	failure;
	bool					retry_selected;
	ActuatorCalib_State		drawn_state;
	ActuatorCalib_Failure	drawn_failure;
	bool					drawn_retry_selected;
	bool					drawn_centering;
	uint16_t				position_adc;
	uint16_t				drawn_position_adc;
	uint16_t				slider_target_adc;
	UI_Slider				slider;
	uint8_t					level;
	bool					step_right;
	uint16_t				step_ms;
	uint8_t					drawn_level;
	bool					drawn_step_right;
	uint16_t				drawn_step_ms;
	UI_Slider				step_slider;
} UI_ActuatorCalibContext;

static UI_ActuatorCalibContext actuator_calib_ui;

static bool ActuatorCalibCenteringControls(void);

static int8_t ActuatorCalibPhase(ActuatorCalib_State state) {
	switch (state) {
		case ACTUATOR_CALIB_CENTERING:
		case ACTUATOR_CALIB_WAIT_ZERO:
			return 0;
		case ACTUATOR_CALIB_SWEEP:
			return 1;
		default:
			return -1;
	}
}

static const char* ActuatorCalibFailureText(ActuatorCalib_Failure failure) {
	switch (failure) {
		case ACTUATOR_CALIB_FAILURE_ACTUATOR:
			return "Actuator fault";
		case ACTUATOR_CALIB_FAILURE_INTERLOCK:
			return "Interlock open";
		case ACTUATOR_CALIB_FAILURE_POSITION:
			return "Position reading not valid";
		default:
			return "";
	}
}

static const char* ActuatorCalibLine(uint8_t index, FontId* font, uint16_t* color) {
	*font = FONT_INTER_MEDIUM_12;
	*color = UI_TEXT_COLOR;

	if (	actuator_calib_ui.failure != ACTUATOR_CALIB_FAILURE_NONE	&&
			actuator_calib_ui.state != ACTUATOR_CALIB_READY		&&
			actuator_calib_ui.state != ACTUATOR_CALIB_FAILED) {
		if (index == 0) {
			*font = FONT_INTER_BOLD_14;
			*color = UI_ERROR_COLOR;
			return ActuatorCalibFailureText(actuator_calib_ui.failure);
		}
		if (index == 1) {
			return "Please wait";
		}
		return NULL;
	}

	switch (actuator_calib_ui.state) {
		case ACTUATOR_CALIB_WAIT_CALIB:
			if (index == 0) {
				return "Waiting Road Side";
			} else if (index == 1) {
				return "Please wait";
			}
			return NULL;
		case ACTUATOR_CALIB_CENTERING:
			if (index == 0) {
				return "Center the steering";
			}
			return NULL;
		case ACTUATOR_CALIB_WAIT_ZERO:
			if (index == 0) {
				return "Confirming zero";
			} else if (index == 1) {
				return "Please wait";
			}
			return NULL;
		case ACTUATOR_CALIB_SWEEP:
			if (index == 0) {
				return "Sweep in progress";
			} else if (index == 1) {
				return "Please wait";
			}
			return NULL;
		case ACTUATOR_CALIB_READY:
			*font = FONT_INTER_BOLD_14;
			*color = UI_OK_COLOR;
			if (index == 0) {
				return "Calibration";
			} else if (index == 1) {
				return "Complete";
			}
			return NULL;
		case ACTUATOR_CALIB_FAILED:
			if (index == 0) {
				*font = FONT_INTER_BOLD_14;
				*color = UI_ERROR_COLOR;
				return "Calibration";
			} else if (index == 1) {
				*font = FONT_INTER_BOLD_14;
				*color = UI_ERROR_COLOR;
				return "Failed";
			} else if (index == 2) {
				*font = FONT_INTER_MEDIUM_10;
				return ActuatorCalibFailureText(actuator_calib_ui.failure);
			}
			return NULL;
		default:
			return NULL;
	}
}

static const char* ActuatorCalibHint(void) {
	switch (actuator_calib_ui.state) {
		case ACTUATOR_CALIB_CENTERING:
			if (actuator_calib_ui.failure != ACTUATOR_CALIB_FAILURE_NONE) {
				return "Please wait";
			}
			return "LEFT/RIGHT: step  OK: confirm";
		case ACTUATOR_CALIB_WAIT_CALIB:
		case ACTUATOR_CALIB_WAIT_ZERO:
		case ACTUATOR_CALIB_SWEEP:
			return "Please wait";
		default:
			return "";
	}
}

static void ActuatorCalibOptionColors(uint8_t index, uint16_t* fill, uint16_t* border,
		uint16_t* text_color) {
	bool selected;
	if (index == 0) {
		selected = !actuator_calib_ui.retry_selected;
	} else {
		selected = actuator_calib_ui.retry_selected;
	}

	if (selected) {
		*fill = UI_SELECTION_COLOR;
		*border = UI_ACCENT_COLOR;
		*text_color = UI_TEXT_COLOR;
	} else {
		*fill = UI_CARD_BACKGROUND;
		*border = UI_BORDER_COLOR;
		*text_color = UI_MUTED_COLOR;
	}
}

static void ActuatorCalibStartRender(const App_View* view) {
	actuator_calib_ui.state = view->actuator_calib;
	actuator_calib_ui.failure = view->actuator_calib_failure;
	actuator_calib_ui.retry_selected = view->actuator_calib_retry;
	actuator_calib_ui.position_adc = view->actuator_calib_position_adc;
	actuator_calib_ui.level = view->actuator_calib_level;
	actuator_calib_ui.step_right = view->actuator_calib_step_right;
	actuator_calib_ui.step_ms = view->actuator_calib_step_ms;

	if (!actuator_calib_ui.active) {
		actuator_calib_ui.active = true;
		actuator_calib_ui.entering = true;
		actuator_calib_ui.drawn_position_adc = 0;
		UI_Slider_init(&actuator_calib_ui.slider, &actuator_calib_slider_config);
		UI_Slider_init(&actuator_calib_ui.step_slider, &actuator_calib_step_slider_config);
	}
	UI_Slider_startRendering(&actuator_calib_ui.step_slider,
		actuator_calib_ui.step_ms, true);
	const bool leaving_centering =	actuator_calib_ui.drawn_centering	&&
									!ActuatorCalibCenteringControls();
	actuator_calib_ui.rendering = true;
	actuator_calib_ui.slider_updating = false;
	actuator_calib_ui.redraw_slider = actuator_calib_ui.entering || leaving_centering;
	if (actuator_calib_ui.entering || leaving_centering) {
		actuator_calib_ui.slider_target_adc = actuator_calib_ui.position_adc;
		UI_Slider_startRendering(&actuator_calib_ui.slider,
			actuator_calib_ui.slider_target_adc, true);
	}
	actuator_calib_ui.step = 0;
}

static void ActuatorCalibCenteringButtonColors(bool selected, uint16_t* fill,
		uint16_t* border, uint16_t* text_color) {
	if (selected) {
		*fill = UI_SELECTION_COLOR;
		*border = UI_ACCENT_COLOR;
		*text_color = UI_TEXT_COLOR;
	} else {
		*fill = UI_CARD_BACKGROUND;
		*border = UI_BORDER_COLOR;
		*text_color = UI_MUTED_COLOR;
	}
}

// Centering phase has its own layout: Move SX / Move DX buttons, step duration
// slider and Confirm, navigated with UP/DOWN and LEFT/RIGHT/OK
static bool ActuatorCalibCenteringRenderStep(void) {
	while (true) {
		switch (actuator_calib_ui.step) {
			case 0:
				ST7789_Fill(0, HEADER_HEIGHT, ST7789_WIDTH - 1, ST7789_HEIGHT - 1, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 1:
				ST7789_DrawRoundedRectangle(8, 27, 150, 28, 5, UI_ACCENT_COLOR,
					UI_SELECTION_COLOR, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 2:
				ST7789_WriteTextField(12, 33, 142, "ZERO", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, UI_TEXT_COLOR, UI_SELECTION_COLOR);
				actuator_calib_ui.step++;
				return false;
			case 3:
				ST7789_DrawRoundedRectangle(162, 27, 150, 28, 5, UI_BORDER_COLOR,
					UI_CARD_BACKGROUND, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 4:
				ST7789_WriteTextField(166, 33, 142, "POSITION SWEEP", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, UI_MUTED_COLOR, UI_CARD_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 5:
				ST7789_WriteTextField(24, 63, 272, "Center the steering",
					FONT_INTER_MEDIUM_12, ST7789_TEXT_CENTER, UI_TEXT_COLOR, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 6: {
				uint16_t fill, border, text_color;
				ActuatorCalibCenteringButtonColors(
					actuator_calib_ui.level == 0 && !actuator_calib_ui.step_right,
					&fill, &border, &text_color);
				ST7789_DrawRoundedRectangle(16, 90, 136, 30, 5, border, fill, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			}
			case 7: {
				uint16_t fill, border, text_color;
				ActuatorCalibCenteringButtonColors(
					actuator_calib_ui.level == 0 && !actuator_calib_ui.step_right,
					&fill, &border, &text_color);
				ST7789_WriteTextField(20, 97, 128, "Move SX", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, text_color, fill);
				actuator_calib_ui.step++;
				return false;
			}
			case 8: {
				uint16_t fill, border, text_color;
				ActuatorCalibCenteringButtonColors(
					actuator_calib_ui.level == 0 && actuator_calib_ui.step_right,
					&fill, &border, &text_color);
				ST7789_DrawRoundedRectangle(168, 90, 136, 30, 5, border, fill, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			}
			case 9: {
				uint16_t fill, border, text_color;
				ActuatorCalibCenteringButtonColors(
					actuator_calib_ui.level == 0 && actuator_calib_ui.step_right,
					&fill, &border, &text_color);
				ST7789_WriteTextField(172, 97, 128, "Move DX", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, text_color, fill);
				actuator_calib_ui.step++;
				return false;
			}
			case 10: {
				char text[16];
				snprintf(text, sizeof(text), "Step %u ms", (unsigned)actuator_calib_ui.step_ms);
				uint16_t color = UI_MUTED_COLOR;
				if (actuator_calib_ui.level == 1) {
					color = UI_TEXT_COLOR;
				}
				ST7789_WriteTextField(24, 127, 272, text, FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			}
			case 11:
				if (!UI_Slider_render(&actuator_calib_ui.step_slider)) {
					return false;
				}
				actuator_calib_ui.step++;
				continue;
			case 12: {
				uint16_t fill, border, text_color;
				ActuatorCalibCenteringButtonColors(actuator_calib_ui.level == 2,
					&fill, &border, &text_color);
				ST7789_DrawRoundedRectangle(72, 164, 176, 30, 5, border, fill, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			}
			case 13: {
				uint16_t fill, border, text_color;
				ActuatorCalibCenteringButtonColors(actuator_calib_ui.level == 2,
					&fill, &border, &text_color);
				ST7789_WriteTextField(76, 171, 168, "Confirm", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, text_color, fill);
				actuator_calib_ui.step++;
				return false;
			}
			default:
				actuator_calib_ui.drawn_state = actuator_calib_ui.state;
				actuator_calib_ui.drawn_failure = actuator_calib_ui.failure;
				actuator_calib_ui.drawn_retry_selected = actuator_calib_ui.retry_selected;
				actuator_calib_ui.drawn_level = actuator_calib_ui.level;
				actuator_calib_ui.drawn_step_right = actuator_calib_ui.step_right;
				actuator_calib_ui.drawn_step_ms = actuator_calib_ui.step_ms;
				actuator_calib_ui.drawn_centering = true;
				actuator_calib_ui.rendering = false;
				return true;
		}
	}
}

static bool ActuatorCalibCenteringControls(void) {
	return	actuator_calib_ui.state == ACTUATOR_CALIB_CENTERING	&&
			actuator_calib_ui.failure == ACTUATOR_CALIB_FAILURE_NONE;
}

static bool ActuatorCalibRenderStep(void) {
	if (ActuatorCalibCenteringControls()) {
		return ActuatorCalibCenteringRenderStep();
	}
	const bool result =	actuator_calib_ui.state == ACTUATOR_CALIB_READY	||
						actuator_calib_ui.state == ACTUATOR_CALIB_FAILED;

	while (true) {
		switch (actuator_calib_ui.step) {
			case 0:
				actuator_calib_ui.step++;
				if (actuator_calib_ui.entering) {
					actuator_calib_ui.entering = false;
					ST7789_Fill(0, HEADER_HEIGHT, ST7789_WIDTH - 1, ST7789_HEIGHT - 1, UI_BACKGROUND);
					return false;
				}
				continue;
			case 1: {
				const uint8_t phase = ActuatorCalibPhase(actuator_calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t border = UI_BORDER_COLOR;
				if (phase == 0) {
					fill = UI_SELECTION_COLOR;
					border = UI_ACCENT_COLOR;
				}
				ST7789_DrawRoundedRectangle(8, 27, 150, 28, 5, border, fill, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			}
			case 2: {
				const uint8_t phase = ActuatorCalibPhase(actuator_calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t color = UI_MUTED_COLOR;
				if (phase == 0) {
					fill = UI_SELECTION_COLOR;
					color = UI_TEXT_COLOR;
				}
				ST7789_WriteTextField(12, 33, 142, "ZERO", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color, fill);
				actuator_calib_ui.step++;
				return false;
			}
			case 3: {
				const uint8_t phase = ActuatorCalibPhase(actuator_calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t border = UI_BORDER_COLOR;
				if (phase == 1) {
					fill = UI_SELECTION_COLOR;
					border = UI_ACCENT_COLOR;
				}
				ST7789_DrawRoundedRectangle(162, 27, 150, 28, 5, border, fill, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			}
			case 4: {
				const uint8_t phase = ActuatorCalibPhase(actuator_calib_ui.state);
				uint16_t fill = UI_CARD_BACKGROUND;
				uint16_t color = UI_MUTED_COLOR;
				if (phase == 1) {
					fill = UI_SELECTION_COLOR;
					color = UI_TEXT_COLOR;
				}
				ST7789_WriteTextField(166, 33, 142, "POSITION SWEEP", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color, fill);
				actuator_calib_ui.step++;
				return false;
			}
			case 5:
				ST7789_DrawFilledRectangle(16, 62, 288, 90, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 6:
			case 7:
			case 8:
			case 9: {
				static const uint16_t line_y[] = {68, 88, 108, 128};
				const uint8_t index = actuator_calib_ui.step - 6;
				FontId font;
				uint16_t color;
				const char* line = ActuatorCalibLine(index, &font, &color);
				actuator_calib_ui.step++;
				if (line == NULL) {
					continue;
				}
				ST7789_WriteTextField(24, line_y[index], 272, line, font,
					ST7789_TEXT_CENTER, color, UI_BACKGROUND);
				return false;
			}
			case 10:
				ST7789_DrawFilledRectangle(0, 198, 320, 42, UI_BACKGROUND);
				actuator_calib_ui.step++;
				return false;
			case 11:
				if (result) {
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					ActuatorCalibOptionColors(0, &fill, &border, &text_color);
					ST7789_DrawRoundedRectangle(32, 202, 120, 28, 5,
						border, fill, UI_BACKGROUND);
				} else {
					ST7789_WriteTextField(24, 208, 272, ActuatorCalibHint(),
						FONT_INTER_MEDIUM_10, ST7789_TEXT_CENTER, UI_MUTED_COLOR,
						UI_BACKGROUND);
				}
				actuator_calib_ui.step++;
				return false;
			case 12:
				if (!result) {
					actuator_calib_ui.step++;
					continue;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					ActuatorCalibOptionColors(0, &fill, &border, &text_color);
					ST7789_WriteTextField(36, 208, 112, "Exit", FONT_INTER_MEDIUM_12,
						ST7789_TEXT_CENTER, text_color, fill);
				}
				actuator_calib_ui.step++;
				return false;
			case 13:
				if (!result) {
					actuator_calib_ui.step++;
					continue;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					ActuatorCalibOptionColors(1, &fill, &border, &text_color);
					ST7789_DrawRoundedRectangle(168, 202, 120, 28, 5,
						border, fill, UI_BACKGROUND);
				}
				actuator_calib_ui.step++;
				return false;
			case 14:
				if (!result) {
					actuator_calib_ui.step++;
					continue;
				}
				{
					uint16_t fill;
					uint16_t border;
					uint16_t text_color;
					ActuatorCalibOptionColors(1, &fill, &border, &text_color);
					ST7789_WriteTextField(172, 208, 112, "Retry", FONT_INTER_MEDIUM_12,
						ST7789_TEXT_CENTER, text_color, fill);
				}
				actuator_calib_ui.step++;
				return false;
			case 15:
				if (actuator_calib_ui.redraw_slider) {
					if (!UI_Slider_render(&actuator_calib_ui.slider)) {
						return false;
					}
					actuator_calib_ui.redraw_slider = false;
					actuator_calib_ui.drawn_position_adc =
						actuator_calib_ui.slider_target_adc;
				}
				actuator_calib_ui.step++;
				continue;
			default:
				actuator_calib_ui.drawn_state = actuator_calib_ui.state;
				actuator_calib_ui.drawn_failure = actuator_calib_ui.failure;
				actuator_calib_ui.drawn_retry_selected = actuator_calib_ui.retry_selected;
				actuator_calib_ui.drawn_level = actuator_calib_ui.level;
				actuator_calib_ui.drawn_step_right = actuator_calib_ui.step_right;
				actuator_calib_ui.drawn_step_ms = actuator_calib_ui.step_ms;
				actuator_calib_ui.drawn_centering = false;
				actuator_calib_ui.rendering = false;
				return true;
		}
	}
}

static bool ActuatorCalibProcess(const App_View* view) {
	actuator_calib_ui.position_adc = view->actuator_calib_position_adc;

	const bool changed =	!actuator_calib_ui.active ||
							view->actuator_calib != actuator_calib_ui.drawn_state ||
							view->actuator_calib_failure != actuator_calib_ui.drawn_failure ||
							view->actuator_calib_retry != actuator_calib_ui.drawn_retry_selected ||
							view->actuator_calib_level != actuator_calib_ui.drawn_level ||
							view->actuator_calib_step_right != actuator_calib_ui.drawn_step_right ||
							view->actuator_calib_step_ms != actuator_calib_ui.drawn_step_ms ||
							ActuatorCalibCenteringControls() != actuator_calib_ui.drawn_centering;
	if (changed && !actuator_calib_ui.rendering) {
		ActuatorCalibStartRender(view);
	}
	if (actuator_calib_ui.rendering) {
		return ActuatorCalibRenderStep();
	}
	if (	!ActuatorCalibCenteringControls()							&&
			actuator_calib_ui.position_adc != actuator_calib_ui.drawn_position_adc) {
		if (!actuator_calib_ui.slider_updating) {
			actuator_calib_ui.slider_target_adc = actuator_calib_ui.position_adc;
			UI_Slider_startRendering(&actuator_calib_ui.slider,
				actuator_calib_ui.slider_target_adc, false);
			actuator_calib_ui.slider_updating = true;
		}
		if (!UI_Slider_render(&actuator_calib_ui.slider)) {
			return false;
		}
		actuator_calib_ui.drawn_position_adc = actuator_calib_ui.slider_target_adc;
		actuator_calib_ui.slider_updating = false;
	}
	return true;
}

bool UI_Settings_Process(const App_View *current, bool draw)
{
	if (current->page != settings.page) {
		settings.first_frame = true;
		settings.rendering = false;
		calib_ui.active = false;
		calib_ui.header_started = false;
		calib_ui.rendering = false;
		calib_ui.wheel_only = false;
		actuator_calib_ui.active = false;
		actuator_calib_ui.header_started = false;
		actuator_calib_ui.rendering = false;
		actuator_calib_ui.slider_updating = false;
		return false;
	}
	if (UI_FullRedrawRequested()) {
		settings.first_frame = true;
		settings.rendering = false;
		calib_ui.active = false;
		calib_ui.header_started = false;
		calib_ui.rendering = false;
		calib_ui.wheel_only = false;
		actuator_calib_ui.active = false;
		actuator_calib_ui.header_started = false;
		actuator_calib_ui.rendering = false;
		actuator_calib_ui.slider_updating = false;
	}
	if (!draw) {
		settings.rendering = false;
		return false;
	}
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		return false;
	}

	if (current->menu_mode == APP_MENU_STEERING_CALIB) {
		if (!calib_ui.header_started) {
			UI_ChromeFooterReset();
			UI_Header_startUpdate(&settings.header, settings.page, "SETTINGS");
			calib_ui.header_started = true;
		}
		if (!UI_Header_render(&settings.header)) {
			return false;
		}
		return CalibProcess(current);
	}
	if (current->menu_mode == APP_MENU_ACTUATOR_CALIB) {
		if (!actuator_calib_ui.header_started) {
			UI_ChromeFooterReset();
			UI_Header_startUpdate(&settings.header, settings.page, "Calibration");
			actuator_calib_ui.header_started = true;
		}
		if (!UI_Header_render(&settings.header)) {
			return false;
		}
		return ActuatorCalibProcess(current);
	}
	if (calib_ui.active) {
		calib_ui.active = false;
		calib_ui.header_started = false;
		calib_ui.rendering = false;
		calib_ui.wheel_only = false;
		settings.rendering = false;
		settings.first_frame = true;
		ST7789_Fill(0, HEADER_HEIGHT, ST7789_WIDTH - 1, ST7789_HEIGHT - 1, UI_BACKGROUND);
		return false;
	}
	if (actuator_calib_ui.active) {
		actuator_calib_ui.active = false;
		actuator_calib_ui.header_started = false;
		actuator_calib_ui.rendering = false;
		actuator_calib_ui.slider_updating = false;
		settings.rendering = false;
		settings.first_frame = true;
		ST7789_Fill(0, HEADER_HEIGHT, ST7789_WIDTH - 1, ST7789_HEIGHT - 1, UI_BACKGROUND);
		return false;
	}

	if (!settings.rendering) {
		if (settings.first_frame) {
			PrepareRender();
		}
		settings.render_view = *current;
		settings.render_started_at_ms = HAL_GetTick();
		settings.developer_started = false;
		if (!settings.first_frame && settings.drawn_view.settings->developer_mode && !current->settings->developer_mode) {
			UI_Header_startRendering(&settings.header, settings.page, "SETTINGS");
		}
		if (settings.first_frame || settings.driving_mode.driving_mode != current->operating.drive_mode) {
			UI_DrivingMode_startRendering(&settings.driving_mode, current->operating.drive_mode);
		}
		PrepareDirty();
		if (	(settings.render_view.menu_mode == APP_MENU_EDIT)	&&
				(settings.dirty_panel || settings.dirty_value)) {
			const App_MenuItem *item = &settings.render_view.menu->items[
				settings.render_view.selected_item];
			if (settings.dirty_panel) {
				PrepareEditSlider(item->parameter);
				UI_Slider_startRendering(&settings.slider, settings.render_view.edit_value, true);
			} else {
				UI_Slider_startRendering(&settings.slider, settings.render_view.edit_value, false);
			}
		}
		settings.rendering = true;
	}
	const App_View *view = &settings.render_view;

	if (!UI_Header_render(&settings.header)) {
		return false;
	}

	bool list = view->menu_mode == APP_MENU_LIST;
	ST7789_Result result = ST7789_OK;

	// Drain the parts marked by PrepareDirty, one drawing call for each invocation
	while (true) {
		switch (settings.step) {
			case 0:
				if (!settings.dirty_head) {
					settings.step++;
					continue;
				}
				FormatMenuPath(view->menu);
				result = ST7789_WriteTextField(12, 31, 248, settings.path,
					FONT_INTER_MEDIUM_10, ST7789_TEXT_LEFT, UI_MUTED_COLOR, UI_BACKGROUND);
				break;
			case 1:
				if (!settings.dirty_head) {
					settings.step++;
					continue;
				}
				settings.text[0] = '\0';
				if (list) {
					snprintf(settings.text, sizeof(settings.text), "%u / %u",
						(unsigned)view->selected_item + 1U, (unsigned)view->menu->item_count);
				}
				result = ST7789_WriteTextField(264, 31, 44, settings.text,
					FONT_INTER_MEDIUM_10, ST7789_TEXT_RIGHT, UI_ACCENT_COLOR, UI_BACKGROUND);
				break;
			case 2:
				if (!settings.clear_list) {
					settings.step++;
					continue;
				}
				result = ST7789_DrawFilledRectangle(12, SETTINGS_LIST_Y, SETTINGS_LIST_WIDTH,
					SETTINGS_LIST_HEIGHT, UI_BACKGROUND);
				break;
			case 3:
				if (!settings.dirty_list) {
					settings.step++;
					continue;
				}
				if (settings.row == SETTINGS_VISIBLE_ITEMS) {
					settings.step++;
					continue;
				}
				if ((settings.dirty_rows & (1U << settings.row)) == 0) {
					settings.row++;
					continue;
				}
				if (ProcessRow(view, settings.row)) {
					settings.row++;
					continue;
				}
				return false;
			case 4:
				if (!settings.dirty_panel) {
					settings.step++;
					continue;
				}
				if (view->menu_mode == APP_MENU_EDIT) {
					if (ProcessEditPanel(view)) {
						settings.step++;
						continue;
					}
					return false;
				}
				if (ProcessPanel(view)) {
					settings.step++;
					continue;
				}
				return false;
			case 5:
				if (!settings.dirty_value) {
					settings.step++;
					continue;
				}
				if (ProcessEditValue(view)) {
					settings.step++;
					continue;
				}
				return false;
			default:
				return FinishRender(view);
		}
		break;
	}

	if (result == ST7789_OK) {
		settings.step++;
	}
	return false;
}
