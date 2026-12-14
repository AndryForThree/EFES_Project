#include "UI_can.h"
#include "CAN.h"
#include "CAN_Protocol.h"
#include "st7789.h"
#include <stdio.h>
#include <string.h>

// Fixed status header, then column labels, then the scrolling rows
#define CAN_STATUS_Y		22
#define CAN_STATUS_HEIGHT	20
#define CAN_LABELS_HEIGHT	15
#define CAN_ROWS_BOTTOM		203

#define CAN_ROW_HEIGHT		28
#define CAN_ROW_PITCH		30
#define CAN_CHILD_HEIGHT	16

#define CAN_ERROR_COUNT		(sizeof(error_names) / sizeof(error_names[0]))

// Status row, six messages and the children of the expanded one
#define CAN_MAX_ITEMS		16

typedef enum {
	ITEM_STATUS,
	ITEM_MESSAGE,
	ITEM_FIELD,
	ITEM_BYTE,
	ITEM_ERROR
} CanItemKind;

typedef struct {
	CanItemKind	kind;
	uint8_t		slot;	// Message slot for MESSAGE, FIELD and BYTE
	uint8_t		index;	// Field, byte or error counter index
	uint16_t	y;
	uint16_t	height;
} CanItem;

typedef enum {
	PHASE_CLEAR, PHASE_HEADER, PHASE_LABELS, PHASE_ITEMS, PHASE_DRIVING, PHASE_FINISH
} CanPhase;

// How much of the page the current render has to repaint
typedef enum {
	MODE_FULL,		// Clear the content area and repaint everything
	MODE_PARTIAL,	// Repaint only the rows whose selection changed
	MODE_REFRESH	// Repaint only the changing values of the visible rows
} CanMode;

enum {
	MSG_RECT, MSG_ACCENT, MSG_ID, MSG_DIR, MSG_NAME, MSG_CNT, MSG_AGE, MSG_ARROW, MSG_SUBS
};

enum {
	STATUS_DOT, STATUS_LABEL, STATUS_TOTAL, STATUS_ARROW, STATUS_SUBS
};

enum {
	CHILD_BG, CHILD_NAME, CHILD_VALUE, CHILD_SUBS
};

enum {
	LABEL_ID, LABEL_DIR, LABEL_NAME, LABEL_CNT, LABEL_AGE, LABEL_COUNT
};

// Error counter rows, one per CAN_ErrorCounts field
static const char* const error_names[] = {
	"STUFF", "FORM", "ACK", "BIT REC", "BIT DOM", "CRC", "UNCLASS"
};

static UI_Header header;

typedef struct {
	App_View			run;
	App_View			drawn;
	CAN_Message			messages[CAN_MESSAGE_CAPACITY];
	CAN_Message			drawn_messages[CAN_MESSAGE_CAPACITY];
	CAN_BusState		bus;
	CAN_BusState		drawn_bus;
	CAN_ErrorCounts		errors;
	const CAN_Protocol_MessageMetadata*	def;
	uint32_t			values[CAN_PROTOCOL_MAX_FIELDS];
	bool				decoded;
	CanItem				items[CAN_MAX_ITEMS];
	uint8_t				item_count;
	uint16_t			labels_y;
	uint16_t			rows_top;
	uint16_t			rows_height;
	uint16_t			scroll_total;
	uint16_t			offset;
	int8_t				selected;
	CanMode				mode;
	uint8_t				redraw[2];
	uint8_t				redraw_count;
	bool				rendering;
	bool				first_frame;
	App_Page			page;
	CanPhase			phase;
	uint8_t				item;
	uint8_t				sub;
	uint8_t				label;
	uint16_t			drawn_offset;
	UI_DrivingMode		driving_mode;
	uint32_t			rendered_at_ms;
} UI_Can_Context;

static UI_Can_Context can;

// =========================================================================
// ---------------------------- PRIVATE HELPERS ----------------------------
// =========================================================================

static void TextFitted(char* out, size_t size, const char* text, uint16_t width, FontId font) {
	ST7789_TextSize measured;

	snprintf(out, size, "%s", text);
	while (out[0] != '\0' && ST7789_MeasureText(out, font, &measured) == ST7789_OK &&
			measured.width > width) {
		out[strlen(out) - 1] = '\0';
	}
}

static void FormatAge(char* text, size_t size, uint32_t age_ms) {
	if (age_ms < 1000) {
		snprintf(text, size, "%lu ms", (unsigned long)age_ms);
	} else if (age_ms < 60000) {
		snprintf(text, size, "%lu.%lu s", (unsigned long)(age_ms / 1000),
				(unsigned long)((age_ms % 1000) / 100));
	} else {
		snprintf(text, size, "%lum %lus", (unsigned long)(age_ms / 60000),
				(unsigned long)((age_ms % 60000) / 1000));
	}
}

static uint16_t AgeColor(uint32_t age_ms) {
	if (age_ms <= 100) {
		return CAN_OK_COLOR;
	}
	if (age_ms <= 1000) {
		return CAN_WARNING_COLOR;
	}
	return CAN_ERROR_COLOR;
}

static void FormatField(char* text, size_t size, const CAN_Protocol_FieldMetadata* field, uint32_t raw) {
	if (field->bit_width == 1) {
		snprintf(text, size, "%s", raw != 0 ? "ON" : "OFF");
		return;
	}

	int32_t value = CAN_Protocol_FieldValueInt(field, raw);
	uint32_t scale = 1;
	for (uint8_t i = 0; i < field->decimal_places; i++) {
		scale *= 10;
	}

	char number[32];
	if (field->decimal_places == 0) {
		snprintf(number, sizeof(number), "%ld", (long)value);
	} else {
		uint32_t magnitude = value < 0 ? (uint32_t)(-value) : (uint32_t)value;
		unsigned long whole = (unsigned long)(magnitude / scale);
		unsigned long fraction = (unsigned long)(magnitude % scale);
		char sign = value < 0 ? '-' : '+';
		if (field->decimal_places == 1) {
			snprintf(number, sizeof(number), "%c%lu.%01lu", sign, whole, fraction);
		} else if (field->decimal_places == 2) {
			snprintf(number, sizeof(number), "%c%lu.%02lu", sign, whole, fraction);
		} else {
			snprintf(number, sizeof(number), "%c%lu.%03lu", sign, whole, fraction);
		}
	}

	if (field->unit != NULL && field->unit[0] != '\0') {
		snprintf(text, size, "%s %s", number, field->unit);
	} else {
		snprintf(text, size, "%s", number);
	}
}

static uint32_t ErrorValue(uint8_t index) {
	switch (index) {
		case 0: return can.errors.stuff;
		case 1: return can.errors.form;
		case 2: return can.errors.ack;
		case 3: return can.errors.bit_recessive;
		case 4: return can.errors.bit_dominant;
		case 5: return can.errors.crc;
		default: return can.errors.unclassified;
	}
}

static const char* BusLabel(void) {
	switch (can.bus) {
		case CAN_BUS_ERROR_ACTIVE: return "CAN OK";
		case CAN_BUS_WARNING: return "CAN WARN";
		case CAN_BUS_ERROR_PASSIVE: return "CAN ERR";
		case CAN_BUS_OFF: return "BUS OFF";
		default: return "CAN OFF";
	}
}

static uint16_t BusColor(void) {
	switch (can.bus) {
		case CAN_BUS_ERROR_ACTIVE: return CAN_OK_COLOR;
		case CAN_BUS_WARNING: return CAN_WARNING_COLOR;
		case CAN_BUS_ERROR_PASSIVE: return CAN_ERROR_COLOR;
		case CAN_BUS_OFF: return CAN_ERROR_COLOR;
		default: return CAN_MUTED_COLOR;
	}
}

// =========================================================================
// ------------------------------ ITEM MODEL -------------------------------
// =========================================================================

static uint8_t BuildItems(const App_View* view, const CAN_Message* table, CanItem* items) {
	uint8_t count = 0;

	items[count++] = (CanItem){ .kind = ITEM_STATUS };

	if (view->can_status_open) {
		for (uint8_t i = 0; i < CAN_ERROR_COUNT; i++) {
			items[count++] = (CanItem){ .kind = ITEM_ERROR, .index = i };
		}
	}

	// Seen slots ordered by identifier, so the list never shuffles on updates
	uint8_t order[CAN_MESSAGE_CAPACITY];
	uint8_t seen = 0;
	for (uint8_t i = 0; i < CAN_MESSAGE_CAPACITY; i++) {
		if (table[i].seen) {
			order[seen++] = i;
		}
	}
	for (uint8_t i = 1; i < seen; i++) {
		uint8_t slot = order[i];
		uint8_t j = i;
		while (j > 0 && table[order[j - 1]].frame.id > table[slot].frame.id) {
			order[j] = order[j - 1];
			j--;
		}
		order[j] = slot;
	}

	for (uint8_t i = 0; i < seen; i++) {
		uint8_t slot = order[i];
		items[count++] = (CanItem){ .kind = ITEM_MESSAGE, .slot = slot };

		if (view->can_open_id != (int32_t)table[slot].frame.id) {
			continue;
		}

		const CAN_Protocol_MessageMetadata* def = CAN_Protocol_MessageDefinition(table[slot].frame.id);
		if (def != NULL) {
			for (uint8_t f = 0; f < def->field_count; f++) {
				items[count++] = (CanItem){ .kind = ITEM_FIELD, .slot = slot, .index = f };
			}
		} else {
			for (uint8_t b = 0; b < table[slot].frame.length_bytes; b++) {
				items[count++] = (CanItem){ .kind = ITEM_BYTE, .slot = slot, .index = b };
			}
		}
	}

	return count;
}

// Status and error rows stay fixed; only messages and their children scroll
static bool ItemFixed(CanItemKind kind) {
	return kind == ITEM_STATUS || kind == ITEM_ERROR;
}

static void LayoutItems(void) {
	uint16_t y = can.rows_top;
	for (uint8_t i = 0; i < can.item_count; i++) {
		CanItem* item = &can.items[i];
		switch (item->kind) {
			case ITEM_STATUS:
				item->y = CAN_STATUS_Y;
				item->height = CAN_STATUS_HEIGHT;
				break;
			case ITEM_ERROR:
				item->y = CAN_STATUS_Y + CAN_STATUS_HEIGHT + item->index * CAN_CHILD_HEIGHT;
				item->height = CAN_CHILD_HEIGHT;
				break;
			case ITEM_MESSAGE:
				item->y = y;
				item->height = CAN_ROW_HEIGHT;
				y += CAN_ROW_PITCH;
				break;
			default:
				item->y = y;
				item->height = CAN_CHILD_HEIGHT;
				y += CAN_CHILD_HEIGHT;
				break;
		}
	}
	can.scroll_total = y - can.rows_top;
}

// Line the window up with the selected item, so no row is ever cut in half
static uint16_t ComputeOffset(void) {
	if (ItemFixed(can.items[can.selected].kind) || can.scroll_total <= can.rows_height) {
		return 0;
	}

	uint16_t offset = can.items[can.selected].y - can.rows_top;
	if (offset + can.rows_height > can.scroll_total) {
		offset = can.scroll_total - can.rows_height;
	}
	return offset;
}

static bool ItemVisible(const CanItem* item) {
	if (ItemFixed(item->kind)) {
		return true;
	}
	uint16_t top = item->y - can.rows_top;
	return top >= can.offset && top + item->height <= can.offset + can.rows_height;
}

// Background band behind a selectable child row, lighter when focused
static uint16_t ChildRowBg(uint8_t index) {
	if (index == (uint8_t)can.selected) {
		return CAN_SELECTION_COLOR;
	}
	return UI_BACKGROUND;
}

static void ChildRowHighlight(uint8_t index, uint16_t y) {
	// Always repaint the band, so the highlight of a deselected row is cleared
	ST7789_DrawFilledRectangle(36, y, 268, CAN_CHILD_HEIGHT, ChildRowBg(index));
}

static uint8_t SubsCount(CanItemKind kind) {
	switch (kind) {
		case ITEM_MESSAGE:	return MSG_SUBS;
		case ITEM_STATUS:	return STATUS_SUBS;
		default:			return CHILD_SUBS;
	}
}

static bool SubDynamic(CanItemKind kind, uint8_t sub) {
	if (kind == ITEM_MESSAGE) {
		return sub == MSG_CNT || sub == MSG_AGE;
	}
	if (kind == ITEM_STATUS) {
		return sub == STATUS_TOTAL;
	}
	return sub == CHILD_VALUE;
}

// =========================================================================
// ------------------------------- DRAWING ---------------------------------
// =========================================================================

static bool DrawStatusSub(uint8_t index, uint8_t sub) {
	uint16_t y = CAN_STATUS_Y;
	bool selected = index == can.selected;
	bool open = can.run.can_status_open;

	switch (sub) {
		case STATUS_DOT:
			ST7789_DrawFilledCircle(18, y + CAN_STATUS_HEIGHT / 2, 3, BusColor(), UI_BACKGROUND);
			return true;
		case STATUS_LABEL:
			ST7789_WriteTextField(26, y + 2, 120, BusLabel(), CAN_FONT_STATUS,
					ST7789_TEXT_LEFT, BusColor(), UI_BACKGROUND);
			return true;
		case STATUS_TOTAL: {
			char text[16];
			uint32_t total = CAN_GetErrorTotal();
			if (total > 999) {
				snprintf(text, sizeof(text), "BUS ERR >999");
			} else {
				snprintf(text, sizeof(text), "BUS ERR %lu", (unsigned long)total);
			}
			ST7789_WriteTextField(170, y + 2, 104, text, CAN_FONT_STATUS,
					ST7789_TEXT_RIGHT, CAN_MUTED_COLOR, UI_BACKGROUND);
			return true;
		}
		case STATUS_ARROW: {
			const char* mark = "";
			if (selected) {
				mark = open ? "v" : ">";
			}
			ST7789_WriteTextField(280, y + 2, 14, mark, CAN_FONT_STATUS,
					ST7789_TEXT_RIGHT, CAN_ACCENT_COLOR, UI_BACKGROUND);
			return true;
		}
	}
	return false;
}

static bool DrawMessageSub(uint8_t index, uint8_t sub) {
	const CanItem* item = &can.items[index];
	const CAN_Message* message = &can.messages[item->slot];
	const CAN_Protocol_MessageMetadata* def = CAN_Protocol_MessageDefinition(message->frame.id);
	uint16_t y = item->y - can.offset;
	bool selected = index == can.selected;
	bool open = can.run.can_open_id == (int32_t)message->frame.id;
	uint16_t fill = selected ? CAN_SELECTION_COLOR : UI_CARD_BACKGROUND;
	uint16_t border = (selected || open) ? CAN_ACCENT_COLOR : CAN_BORDER_COLOR;

	switch (sub) {
		case MSG_RECT:
			ST7789_DrawRoundedRectangle(12, y, 296, CAN_ROW_HEIGHT, 5, border, fill, UI_BACKGROUND);
			return true;
		case MSG_ACCENT:
			if (!selected) {
				return false;
			}
			ST7789_DrawFilledRectangle(13, y + 7, 3, 14, CAN_ACCENT_COLOR);
			return true;
		case MSG_ID: {
			char text[12];
			if (message->frame.is_isExtended) {
				snprintf(text, sizeof(text), "0x%08lX", (unsigned long)message->frame.id);
			} else {
				snprintf(text, sizeof(text), "0x%03lX", (unsigned long)message->frame.id);
			}
			char fitted[12];
			TextFitted(fitted, sizeof(fitted), text, 52, CAN_FONT_ROW);
			ST7789_WriteTextField(20, y + 7, 52, fitted, CAN_FONT_ROW, ST7789_TEXT_LEFT,
					CAN_TEXT_COLOR, fill);
			return true;
		}
		case MSG_DIR:
			ST7789_WriteTextField(74, y + 8, 22, message->is_tx ? "TX" : "RX", CAN_FONT_DIR,
					ST7789_TEXT_LEFT, message->is_tx ? CAN_TX_COLOR : CAN_RX_COLOR, fill);
			return true;
		case MSG_NAME: {
			char text[20];
			TextFitted(text, sizeof(text), def != NULL ? def->name : "---", 86, CAN_FONT_ROW);
			ST7789_WriteTextField(100, y + 7, 86, text, CAN_FONT_ROW, ST7789_TEXT_LEFT,
					def != NULL ? CAN_TEXT_COLOR : CAN_MUTED_COLOR, fill);
			return true;
		}
		case MSG_CNT: {
			char text[12];
			char fitted[12];
			snprintf(text, sizeof(text), "%lu", (unsigned long)message->count);
			TextFitted(fitted, sizeof(fitted), text, 36, CAN_FONT_LABEL);
			ST7789_WriteTextField(190, y + 7, 36, fitted, CAN_FONT_LABEL, ST7789_TEXT_RIGHT,
					CAN_MUTED_COLOR, fill);
			return true;
		}
		case MSG_AGE: {
			char text[12];
			uint32_t age_ms = HAL_GetTick() - message->last_ms;
			char fitted[12];
			FormatAge(text, sizeof(text), age_ms);
			TextFitted(fitted, sizeof(fitted), text, 44, CAN_FONT_ROW);
			ST7789_WriteTextField(230, y + 7, 44, fitted, CAN_FONT_ROW, ST7789_TEXT_RIGHT,
					AgeColor(age_ms), fill);
			return true;
		}
		case MSG_ARROW:
			if (!selected) {
				return false;
			}
			ST7789_WriteTextField(280, y + 7, 14, open ? "v" : ">", CAN_FONT_ROW,
					ST7789_TEXT_RIGHT, CAN_ACCENT_COLOR, fill);
			return true;
	}
	return false;
}

static bool DrawFieldSub(uint8_t index, uint8_t sub) {
	const CanItem* item = &can.items[index];
	const CAN_Protocol_FieldMetadata* field = &can.def->fields[item->index];
	uint16_t y = item->y - can.offset;

	uint16_t bg = ChildRowBg(index);

	switch (sub) {
		case CHILD_BG:
			ChildRowHighlight(index, y);
			return true;
		case CHILD_NAME: {
			char text[20];
			TextFitted(text, sizeof(text), field->name, 130, CAN_FONT_CHILD);
			ST7789_WriteTextField(40, y + 1, 130, text, CAN_FONT_CHILD, ST7789_TEXT_LEFT,
					CAN_MUTED_COLOR, bg);
			return true;
		}
		case CHILD_VALUE: {
			char text[48];
			if (can.decoded) {
				FormatField(text, sizeof(text), field, can.values[item->index]);
			} else {
				snprintf(text, sizeof(text), "---");
			}
			char fitted[48];
			TextFitted(fitted, sizeof(fitted), text, 120, CAN_FONT_CHILD);
			ST7789_WriteTextField(174, y + 1, 120, fitted, CAN_FONT_CHILD, ST7789_TEXT_RIGHT,
					CAN_TEXT_COLOR, bg);
			return true;
		}
	}
	return false;
}

static bool DrawByteSub(uint8_t index, uint8_t sub) {
	const CanItem* item = &can.items[index];
	const CAN_Message* message = &can.messages[item->slot];
	uint16_t y = item->y - can.offset;
	uint8_t value = message->frame.data[item->index];

	uint16_t bg = ChildRowBg(index);

	switch (sub) {
		case CHILD_BG:
			ChildRowHighlight(index, y);
			return true;
		case CHILD_NAME: {
			char text[12];
			snprintf(text, sizeof(text), "Byte %u", (unsigned)item->index);
			ST7789_WriteTextField(40, y + 1, 80, text, CAN_FONT_CHILD, ST7789_TEXT_LEFT,
					CAN_MUTED_COLOR, bg);
			return true;
		}
		case CHILD_VALUE: {
			char text[16];
			snprintf(text, sizeof(text), "%02X (%u)", value, (unsigned)value);
			ST7789_WriteTextField(124, y + 1, 170, text, CAN_FONT_CHILD, ST7789_TEXT_RIGHT,
					CAN_TEXT_COLOR, bg);
			return true;
		}
	}
	return false;
}

static bool DrawErrorSub(uint8_t index, uint8_t sub) {
	const CanItem* item = &can.items[index];
	uint16_t y = item->y;

	uint16_t bg = ChildRowBg(index);

	switch (sub) {
		case CHILD_BG:
			ChildRowHighlight(index, y);
			return true;
		case CHILD_NAME:
			ST7789_WriteTextField(40, y + 1, 110, error_names[item->index], CAN_FONT_CHILD,
					ST7789_TEXT_LEFT, CAN_MUTED_COLOR, bg);
			return true;
		case CHILD_VALUE: {
			char text[12];
			snprintf(text, sizeof(text), "%lu", (unsigned long)ErrorValue(item->index));
			ST7789_WriteTextField(154, y + 1, 140, text, CAN_FONT_CHILD, ST7789_TEXT_RIGHT,
					CAN_TEXT_COLOR, bg);
			return true;
		}
	}
	return false;
}

static bool DrawItemSub(uint8_t index, uint8_t sub) {
	switch (can.items[index].kind) {
		case ITEM_STATUS:	return DrawStatusSub(index, sub);
		case ITEM_MESSAGE:	return DrawMessageSub(index, sub);
		case ITEM_FIELD:	return DrawFieldSub(index, sub);
		case ITEM_BYTE:		return DrawByteSub(index, sub);
		case ITEM_ERROR:	return DrawErrorSub(index, sub);
	}
	return false;
}

static void DrawLabel(uint8_t index) {
	switch (index) {
		case LABEL_ID:
			ST7789_WriteTextField(20, can.labels_y, 52, "ID", CAN_FONT_LABEL, ST7789_TEXT_LEFT,
					CAN_MUTED_COLOR, UI_BACKGROUND);
			break;
		case LABEL_DIR:
			ST7789_WriteTextField(74, can.labels_y, 22, "DIR", CAN_FONT_LABEL, ST7789_TEXT_LEFT,
					CAN_MUTED_COLOR, UI_BACKGROUND);
			break;
		case LABEL_NAME:
			ST7789_WriteTextField(100, can.labels_y, 86, "NAME", CAN_FONT_LABEL, ST7789_TEXT_LEFT,
					CAN_MUTED_COLOR, UI_BACKGROUND);
			break;
		case LABEL_CNT:
			ST7789_WriteTextField(190, can.labels_y, 36, "CNT", CAN_FONT_LABEL, ST7789_TEXT_RIGHT,
					CAN_MUTED_COLOR, UI_BACKGROUND);
			break;
		case LABEL_AGE:
			ST7789_WriteTextField(230, can.labels_y, 44, "AGE", CAN_FONT_LABEL, ST7789_TEXT_RIGHT,
					CAN_MUTED_COLOR, UI_BACKGROUND);
			break;
	}
}


// =========================================================================
// ------------------------------ RENDERING --------------------------------
// =========================================================================

static bool LayoutChanged(const App_View* view) {
	if (view->can_open_id != can.drawn.can_open_id ||
			view->can_status_open != can.drawn.can_status_open ||
			view->operating.drive_mode != can.drawn.operating.drive_mode ||
			can.bus != can.drawn_bus) {
		return true;
	}

	for (uint8_t i = 0; i < CAN_MESSAGE_CAPACITY; i++) {
		if (	can.messages[i].seen != can.drawn_messages[i].seen		||	// Slot appeared or left
				can.messages[i].frame.id != can.drawn_messages[i].frame.id) {	// Different identifier
			return true;
		}
	}
	return false;
}

static void Prepare(const App_View* view) {
	const CAN_Message* table;

	CAN_Messages(&table);

	can.run = *view;
	memcpy(can.messages, table, sizeof(can.messages));
	can.bus = CAN_GetBusState();
	CAN_getErrors(&can.errors);

	can.def = NULL;
	can.decoded = false;
	for (uint8_t i = 0; i < CAN_MESSAGE_CAPACITY; i++) {
		if (!can.messages[i].seen || (int32_t)can.messages[i].frame.id != view->can_open_id) {
			continue;
		}
		can.def = CAN_Protocol_MessageDefinition(can.messages[i].frame.id);
		if (can.def != NULL) {
			can.decoded = CAN_Protocol_DecodeFields(can.def, can.messages[i].frame.data,
					can.messages[i].frame.length_bytes, can.values);
		}
	}

	can.item_count = BuildItems(view, can.messages, can.items);

	uint16_t error_block = view->can_status_open ? CAN_ERROR_COUNT * CAN_CHILD_HEIGHT : 0;
	can.labels_y = CAN_STATUS_Y + CAN_STATUS_HEIGHT + error_block;
	can.rows_top = can.labels_y + CAN_LABELS_HEIGHT;
	can.rows_height = CAN_ROWS_BOTTOM - can.rows_top;
	LayoutItems();

	can.selected = view->can_selected;
	if (can.selected >= (int8_t)can.item_count) {
		can.selected = can.item_count - 1;
	}
	if (can.selected < 0) {
		can.selected = 0;
	}
	can.offset = ComputeOffset();

	if (can.first_frame || can.driving_mode.driving_mode != view->operating.drive_mode) {
		UI_DrivingMode_startRendering(&can.driving_mode, view->operating.drive_mode);
	}

	bool layout_changed = can.first_frame || LayoutChanged(view);
	bool scroll_changed = can.offset != can.drawn_offset;
	bool selection_changed = view->can_selected != can.drawn.can_selected;

	can.redraw_count = 0;
	if (layout_changed || scroll_changed) {
		can.mode = MODE_FULL;
	} else if (selection_changed) {
		can.mode = MODE_PARTIAL;
		// Repaint the row that lost the focus and the one that gained it
		if (can.drawn.can_selected >= 0 && can.drawn.can_selected < can.item_count) {
			can.redraw[can.redraw_count++] = (uint8_t)can.drawn.can_selected;
		}
		if (can.selected != can.drawn.can_selected) {
			can.redraw[can.redraw_count++] = (uint8_t)can.selected;
		}
		if (can.redraw_count == 0) {
			can.mode = MODE_REFRESH;
		}
	} else {
		can.mode = MODE_REFRESH;
	}

	UI_Header_startUpdate(&header, can.page, "CAN MONITOR");
	can.rendered_at_ms = HAL_GetTick();
}

// =========================================================================
// ------------------------------ PUBLIC API -------------------------------
// =========================================================================

void UI_Can_Init(App_Page page) {
	can = (UI_Can_Context){0};
	can.page = page;
	can.first_frame = true;
	can.drawn.can_open_id = -1;
}

void UI_Can_HandleKey(App_View* view, button_event_t event) {
	const CAN_Message* table;

	CAN_Messages(&table);

	CanItem items[CAN_MAX_ITEMS];
	uint8_t count = BuildItems(view, table, items);

	if (view->can_selected >= (int8_t)count) {
		view->can_selected = count - 1;
	}
	if (view->can_selected < 0) {
		view->can_selected = 0;
	}

	if (event.buttonID == BUTTON_DOWN) {
		if (view->can_selected + 1 < (int8_t)count) {
			view->can_selected++;
		}
		return;
	}

	if (event.buttonID == BUTTON_UP) {
		if (view->can_selected > 0) {
			view->can_selected--;
		}
		return;
	}

	if (event.buttonID != BUTTON_OK) {
		return;
	}

	const CanItem* item = &items[view->can_selected];
	if (item->kind == ITEM_STATUS) {
		view->can_status_open = !view->can_status_open;
		view->can_open_id = -1;
	} else if (item->kind == ITEM_MESSAGE) {
		uint32_t id = table[item->slot].frame.id;
		if (view->can_open_id == (int32_t)id) {
			view->can_open_id = -1;
		} else {
			view->can_open_id = (int32_t)id;
			view->can_status_open = false;
		}
	}
}

bool UI_Can_Process(const App_View* current, bool draw) {
	if (current->page != can.page) {
		can.first_frame = true;
		can.rendering = false;
		return false;
	}
	if (UI_FullRedrawRequested()) {
		can.first_frame = true;
		can.rendering = false;
	}
	if (!draw) {
		can.rendering = false;
		return false;
	}
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		return false;
	}

	if (!can.rendering) {
		// Any input redraws at once, the periodic refresh waits for its period
		bool immediate = can.first_frame ||
				current->can_selected != can.drawn.can_selected ||
				current->can_open_id != can.drawn.can_open_id ||
				current->can_status_open != can.drawn.can_status_open ||
				current->operating.drive_mode != can.drawn.operating.drive_mode;

		if (!immediate && (uint32_t)(HAL_GetTick() - can.rendered_at_ms) < CAN_REFRESH_MS) {
			return false;
		}

		Prepare(current);
		can.rendering = true;
		can.phase = (can.mode == MODE_FULL) ? PHASE_CLEAR : PHASE_ITEMS;
		can.item = 0;
		can.sub = 0;
		can.label = 0;
	}

	switch (can.phase) {
		case PHASE_CLEAR:
			ST7789_Fill(0, CAN_STATUS_Y, ST7789_WIDTH - 1, DRIVING_MODE_Y - 1, UI_BACKGROUND);
			can.phase = PHASE_HEADER;
			return false;

		case PHASE_HEADER:
			if (!UI_Header_render(&header)) {
				return false;
			}
			can.phase = PHASE_LABELS;
			return false;

		case PHASE_LABELS:
			DrawLabel(can.label);
			can.label++;
			if (can.label == LABEL_COUNT) {
				can.phase = PHASE_ITEMS;
				can.item = 0;
				can.sub = 0;
			}
			return false;

		case PHASE_ITEMS: {
			uint8_t limit = (can.mode == MODE_PARTIAL) ? can.redraw_count : can.item_count;
			while (can.item < limit) {
				uint8_t index = (can.mode == MODE_PARTIAL) ? can.redraw[can.item] : can.item;
				const CanItem* item = &can.items[index];
				if (can.sub >= SubsCount(item->kind)) {
					can.item++;
					can.sub = 0;
					continue;
				}
				if (can.mode != MODE_PARTIAL && !ItemVisible(item)) {
					can.item++;
					can.sub = 0;
					continue;
				}
				// The periodic refresh only updates the values that can change
				if (can.mode == MODE_REFRESH && !SubDynamic(item->kind, can.sub)) {
					can.sub++;
					continue;
				}
				if (DrawItemSub(index, can.sub)) {
					can.sub++;
					return false;
				}
				can.sub++;
			}
			can.phase = (can.mode == MODE_FULL) ? PHASE_DRIVING : PHASE_FINISH;
			return false;
		}

		case PHASE_DRIVING:
			if (!UI_DrivingMode_render(&can.driving_mode)) {
				return false;
			}
			can.phase = PHASE_FINISH;
			return false;

		case PHASE_FINISH:
			can.drawn = can.run;
			memcpy(can.drawn_messages, can.messages, sizeof(can.drawn_messages));
			can.drawn_bus = can.bus;
			can.drawn_offset = can.offset;
			can.first_frame = false;
			can.rendering = false;
			return true;
	}
	return false;
}
