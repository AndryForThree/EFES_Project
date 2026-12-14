#include "UI_settings.h"
#include "UI_private.h"
#include "st7789.h"
#include <stdio.h>
#include <string.h>

// One bit per visible row inside the redraw mask
#define SETTINGS_ROWS_MASK	((1U << SETTINGS_VISIBLE_ITEMS) - 1U)

typedef struct {
	App_View render_view;
	App_View drawn_view;
	bool rendering;
	bool first_frame;
	App_Page page;
	UI_Header header;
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
	bool dirty_value;		// Only the edited value is drawn again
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

	if (parameter->unit[0] == '\0') {
		snprintf(text, size, "%ld", (long)value);
	} else {
		snprintf(text, size, "%ld %s", (long)value, parameter->unit);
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
	} else if (	first											||
				menu_changed									||
				old_list										||
				(view->menu_mode != old->menu_mode)				||
				(view->selected_item != old->selected_item)) {
		settings.dirty_panel = true;
	} else if (	(view->edit_value != old->edit_value)			&&
				(view->menu_mode == APP_MENU_EDIT)) {
		settings.dirty_value = true;
	} else if (view->confirm_ok != old->confirm_ok ||
		(view->menu_mode == APP_MENU_STEERING_CALIBRATION &&
		 view->steering_calibration != old->steering_calibration)) {
		settings.dirty_panel = true;
	}
}

static const char* CalibrationInstruction(SteeringSensor_State state) {
	switch (state) {
		case STEERING_SENSOR_WAIT_ZERO:
			return "Insert the zero pin and press OK";
		case STEERING_SENSOR_CAPTURE_ZERO:
			return "Reading the zero position...";
		case STEERING_SENSOR_WAIT_SWEEP:
			return "Remove the pin and turn fully left";
		case STEERING_SENSOR_SWEEP:
			return "Turn fully right and press OK";
		case STEERING_SENSOR_FIT_PENDING:
			return "Calculating corrections...";
		case STEERING_SENSOR_CALIBRATION_READY:
			return "Corrections calculated";
		case STEERING_SENSOR_CALIBRATION_FAILED:
			return "Calibration failed";
		default:
			return "Steering sensor unavailable";
	}
}

// Draw the panel of the open menu, one drawing call for each invocation
static bool ProcessPanel(const App_View *view)
{
	const App_Menu *menu = view->menu;
	const App_MenuItem *item = &menu->items[view->selected_item];
	bool closed = view->menu_mode == APP_MENU_CLOSED;
	ST7789_Result result = ST7789_OK;

	switch (settings.panel_step) {
		case 0:
			result = ST7789_DrawRoundedRectangle(12, SETTINGS_LIST_Y, SETTINGS_LIST_WIDTH,
				SETTINGS_LIST_HEIGHT, 6, UI_BORDER_COLOR, UI_CARD_BACKGROUND, UI_BACKGROUND);
			break;
		case 1: {
			const char *title;
			if (closed) {
				title = menu->title;
			} else {
				title = item->label;
			}
			result = WritePanelLine(65, title, FONT_INTER_BOLD_14, UI_ACCENT_COLOR);
			break;
		}
		case 2:
			result = ST7789_DrawFilledRectangle(24, 90, 272, 1, UI_BORDER_COLOR);
			break;
		case 3:
			switch (view->menu_mode) {
				case APP_MENU_CLOSED:
					result = WritePanelLine(108, "Press OK to open the menu",
						FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
					break;
				case APP_MENU_EDIT:
					snprintf(settings.text, sizeof(settings.text), "%ld", (long)view->edit_value);
					result = WritePanelLine(101, settings.text, FONT_RAJDHANI_SEMIBOLD_28, UI_TEXT_COLOR);
					break;
				case APP_MENU_CONFIRM:
					result = WritePanelLine(105, "Start this procedure?",
						FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
					break;
				case APP_MENU_STEERING_CALIBRATION:
					result = WritePanelLine(105, CalibrationInstruction(view->steering_calibration),
						FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
					break;
				default:
					break;
			}
			break;
		case 4:
			if (view->menu_mode == APP_MENU_EDIT) {
				result = WritePanelLine(128, item->parameter->unit, FONT_INTER_MEDIUM_12, UI_ACCENT_COLOR);
			} else if (view->menu_mode == APP_MENU_STEERING_CALIBRATION &&
					   view->steering_calibration == STEERING_SENSOR_WAIT_SWEEP) {
				result = WritePanelLine(128, "Press OK at the left stop", FONT_INTER_MEDIUM_12, UI_TEXT_COLOR);
			}
			break;
		case 5:
			if (view->menu_mode == APP_MENU_EDIT) {
				snprintf(settings.text, sizeof(settings.text), "%ld - %ld %s  |  Step %ld %s",
					(long)item->parameter->minimum, (long)item->parameter->maximum, item->parameter->unit,
					(long)item->parameter->step, item->parameter->unit);
				result = WritePanelLine(151, settings.text, FONT_INTER_MEDIUM_10, UI_MUTED_COLOR);
			} else if (view->menu_mode == APP_MENU_STEERING_CALIBRATION) {
				result = WritePanelLine(151, "LEFT: Back", FONT_INTER_MEDIUM_10, UI_MUTED_COLOR);
			}
			break;
		case 6:
			if (view->menu_mode == APP_MENU_CONFIRM) {
				uint16_t background = UI_CARD_BACKGROUND;
				uint16_t color = UI_BORDER_COLOR;
				if (!view->confirm_ok) {
					background = UI_SELECTION_COLOR;
					color = UI_ACCENT_COLOR;
				}
				result = ST7789_DrawRoundedRectangle(28, 145, 124, 30, 5,
					color,
					background, UI_CARD_BACKGROUND);
			}
			break;
		case 7:
			if (view->menu_mode == APP_MENU_CONFIRM) {
				uint16_t background = UI_CARD_BACKGROUND;
				uint16_t color = UI_MUTED_COLOR;
				if (!view->confirm_ok) {
					background = UI_SELECTION_COLOR;
					color = UI_TEXT_COLOR;
				}
				result = ST7789_WriteTextField(36, 152, 108, "CANCEL", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color,
					background);
			}
			break;
		case 8:
			if (view->menu_mode == APP_MENU_CONFIRM) {
				uint16_t background = UI_CARD_BACKGROUND;
				uint16_t color = UI_BORDER_COLOR;
				if (view->confirm_ok) {
					background = UI_SELECTION_COLOR;
					color = UI_ACCENT_COLOR;
				}
				result = ST7789_DrawRoundedRectangle(168, 145, 124, 30, 5,
					color,
					background, UI_CARD_BACKGROUND);
			}
			break;
		case 9:
			if (view->menu_mode == APP_MENU_CONFIRM) {
				uint16_t background = UI_CARD_BACKGROUND;
				uint16_t color = UI_MUTED_COLOR;
				if (view->confirm_ok) {
					background = UI_SELECTION_COLOR;
					color = UI_TEXT_COLOR;
				}
				result = ST7789_WriteTextField(176, 152, 108, "OK", FONT_INTER_MEDIUM_12,
					ST7789_TEXT_CENTER, color,
					background);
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
	if (view->developer_mode) {
		if (!settings.developer_started) {
			uint32_t elapsed_ms = HAL_GetTick() - settings.render_started_at_ms;
			UI_DeveloperMode_startRendering(&settings.developer_mode, elapsed_ms,
				settings.first_frame || !settings.drawn_view.developer_mode);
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

bool UI_Settings_Process(const App_View *current, bool draw)
{
	if (current->page != settings.page) {
		settings.first_frame = true;
		settings.rendering = false;
		return false;
	}
	if (UI_FullRedrawRequested()) {
		settings.first_frame = true;
		settings.rendering = false;
	}
	if (!draw) {
		settings.rendering = false;
		return false;
	}
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		return false;
	}

	if (!settings.rendering) {
		if (settings.first_frame) {
			PrepareRender();
		}
		settings.render_view = *current;
		settings.render_started_at_ms = HAL_GetTick();
		settings.developer_started = false;
		if (!settings.first_frame && settings.drawn_view.developer_mode && !current->developer_mode) {
			UI_Header_startRendering(&settings.header, settings.page, "SETTINGS");
		}
		PrepareDirty();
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
				snprintf(settings.text, sizeof(settings.text), "%ld", (long)view->edit_value);
				result = WritePanelLine(101, settings.text, FONT_RAJDHANI_SEMIBOLD_28, UI_TEXT_COLOR);
				break;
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
