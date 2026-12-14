#ifndef UI_CAN_H
#define UI_CAN_H

#include "App.h"
#include "UI_private.h"
#include "button.h"

// =======================================================================
// Page customization
// =======================================================================

#define CAN_REFRESH_MS			100U

#define CAN_TEXT_COLOR			UI_TEXT_COLOR
#define CAN_MUTED_COLOR			UI_MUTED_COLOR
#define CAN_BORDER_COLOR		UI_BORDER_COLOR
#define CAN_ACCENT_COLOR		UI_ACCENT_COLOR
// Lighter than UI_SELECTION_COLOR so the focused row stands out in the CAN list
#define CAN_SELECTION_COLOR		0x2AB5U
#define CAN_RX_COLOR			UI_TEAL_COLOR
#define CAN_TX_COLOR			UI_YELLOW_COLOR
#define CAN_OK_COLOR			UI_OK_COLOR
#define CAN_WARNING_COLOR		UI_WARNING_COLOR
#define CAN_ERROR_COLOR			UI_ERROR_COLOR

#define CAN_FONT_ROW			FONT_BARLOW_SEMI_CONDENSED_BOLD_12
#define CAN_FONT_DIR			FONT_BARLOW_SEMI_CONDENSED_BOLD_10
#define CAN_FONT_LABEL			FONT_INTER_MEDIUM_10
#define CAN_FONT_CHILD			FONT_INTER_MEDIUM_10
#define CAN_FONT_STATUS			FONT_BARLOW_SEMI_CONDENSED_BOLD_14

/* Init assigns the page identity once. Process runs every loop and draws the CAN
 * table: any known id gets its metadata and fields, unknown ids show raw bytes.
 * draw grants display access; true means the complete render has finished.
 * HandleKey moves the flattened list cursor and expands the focused row
 */

void UI_Can_Init(App_Page page);
bool UI_Can_Process(const App_View* current, bool draw);
void UI_Can_HandleKey(App_View* view, button_event_t event);

#endif
