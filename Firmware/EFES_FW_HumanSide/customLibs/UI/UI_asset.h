// UI graphics asset presenter
// Author: EFES project
// Loads external assets and presents them through the display

#ifndef UI_ASSET_H
#define UI_ASSET_H

#include <stdbool.h>
#include <stdint.h>
#include "Assets/assets_generated.h"

const GraphicAssetInfo* UI_asset_getInfo(GraphicAssetId asset);

void UI_asset_process(void);
bool UI_asset_needsProcess(void);
void UI_asset_cancel(void);

// Return true when the draw request has finished
bool UI_asset_draw(uint16_t x, uint16_t y, GraphicAssetId asset,
		int16_t angle_deci_deg, uint16_t background);

bool UI_asset_drawSymbol(uint16_t x, uint16_t y, GraphicAssetId asset,
		uint16_t color, uint16_t background);

// Play all asset pages; return true when the slideshow has finished
bool UI_asset_slideshow(uint16_t x, uint16_t y, GraphicAssetId asset, uint16_t period_ms);

#endif
