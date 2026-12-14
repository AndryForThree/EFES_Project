#ifndef UI_PRIVATE_H
#define UI_PRIVATE_H

#include "UI_items.h"

// True while the pages must be drawn again from scratch
bool UI_FullRedrawRequested(void);

// =======================================================================
// Theme
// =======================================================================

#define UI_BACKGROUND			0x0022U
#define UI_CARD_BACKGROUND		0x0884U
#define UI_BORDER_COLOR			0x21ACU
#define UI_SELECTION_COLOR		0x19CEU
#define UI_ACCENT_COLOR			0x36BFU
#define UI_TEXT_COLOR			0xF7DFU
#define UI_MUTED_COLOR			0x8D59U

#define UI_TITLE_COLOR			0x3DFFU
#define UI_OK_COLOR				0x07D0U
#define UI_WARNING_COLOR		0xFE60U
#define UI_DRIVING_MODE_COMFORT_COLOR		0x3934U
#define UI_DRIVING_MODE_ECO_COLOR			0x032CU
#define UI_DRIVING_MODE_SPORT_COLOR			0xB984U
#define UI_DRIVING_MODE_PARK_COLOR			0x630CU
#define UI_TRACK_COLOR			0x2A4AU

#define UI_ERROR_COLOR			0xF800U
#define UI_TEAL_COLOR			0x06D8U
#define UI_YELLOW_COLOR			0xFFE0U
#define UI_MAGENTA_COLOR		0xF81FU
#define UI_BAR_BACKGROUND		0x0043U
#define UI_INACTIVE_COLOR		0x426CU

#endif
