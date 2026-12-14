#ifndef UI_SETTINGS_H
#define UI_SETTINGS_H

#include "UI_private.h"

// =======================================================================
// Page customization
// =======================================================================

#define SETTINGS_VISIBLE_ITEMS	6U
#define SETTINGS_ROW_HEIGHT		31U
#define SETTINGS_ROW_HEIGHT_PX	27U
#define SETTINGS_LIST_Y			52U
#define SETTINGS_LIST_WIDTH		296U
#define SETTINGS_LIST_HEIGHT	(SETTINGS_VISIBLE_ITEMS * SETTINGS_ROW_HEIGHT - 4U)

/* Init assigns the page identity once. Process runs every loop: history uses
 * current data, while drawing uses a private stable snapshot. Leaving the page
 * prepares a full redraw for the next entry without clearing its history.
 * draw grants display access; true means the complete render has finished
 */
void UI_Settings_Init(App_Page page);
bool UI_Settings_Process(const App_View *current, bool draw);

#endif
