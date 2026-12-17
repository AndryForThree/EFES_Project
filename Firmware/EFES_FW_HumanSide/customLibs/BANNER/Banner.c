#include "Banner.h"
#include "UI_private.h"
#include "main.h"
#include <stdio.h>
#include <string.h>

// =======================================================================
// Queue and text limits
// =======================================================================

#define BANNER_QUEUE			8
#define BANNER_PRIMARY_LENGTH	72				// Including the terminator
#define BANNER_SECONDARY_LENGTH	112				// Including the terminator

// =======================================================================
// Geometry
// =======================================================================

#define BANNER_WIDTH			260
#define BANNER_BORDER			3				// Thickness of the blinking border
#define BANNER_PADDING			6				// Space between the border and the text

#define BANNER_PRIMARY_LINES	2
#define BANNER_SECONDARY_LINES	2
#define BANNER_PRIMARY_LINE_H	20				// Line height of the primary font
#define BANNER_SECONDARY_LINE_H	15				// Line height of the secondary font
#define BANNER_FOOTER_H			13
#define BANNER_GAP				2

#define BANNER_HEIGHT		(2 * BANNER_BORDER + 2 * BANNER_PADDING +							\
							BANNER_PRIMARY_LINES * BANNER_PRIMARY_LINE_H + BANNER_GAP +		\
							BANNER_SECONDARY_LINES * BANNER_SECONDARY_LINE_H + BANNER_GAP +	\
							BANNER_FOOTER_H)

#define BANNER_X			((ST7789_WIDTH - BANNER_WIDTH) / 2)
#define BANNER_Y			((ST7789_HEIGHT - BANNER_HEIGHT) / 2)
#define BANNER_INNER_X		(BANNER_X + BANNER_BORDER + BANNER_PADDING)
#define BANNER_INNER_WIDTH	(BANNER_WIDTH - 2 * (BANNER_BORDER + BANNER_PADDING))

#define BANNER_PRIMARY_Y	(BANNER_Y + BANNER_BORDER + BANNER_PADDING)
#define BANNER_SECONDARY_Y	(BANNER_PRIMARY_Y + BANNER_PRIMARY_LINES * BANNER_PRIMARY_LINE_H + BANNER_GAP)
#define BANNER_FOOTER_Y		(BANNER_SECONDARY_Y + BANNER_SECONDARY_LINES * BANNER_SECONDARY_LINE_H + BANNER_GAP)

#define BANNER_ARROW_WIDTH	12

// =======================================================================
// Appearance
// =======================================================================

#define BANNER_PRIMARY_FONT		FONT_INTER_BOLD_16
#define BANNER_SECONDARY_FONT	FONT_INTER_MEDIUM_12
#define BANNER_FOOTER_FONT		FONT_INTER_MEDIUM_10

#define BANNER_FILL_COLOR		UI_CARD_BACKGROUND
#define BANNER_BORDER_ON_COLOR	UI_ERROR_COLOR
#define BANNER_BORDER_OFF_COLOR	UI_BORDER_COLOR
#define BANNER_PRIMARY_COLOR	UI_TEXT_COLOR
#define BANNER_SECONDARY_COLOR	UI_MUTED_COLOR
#define BANNER_FOOTER_COLOR		UI_ACCENT_COLOR

// Blink period of the border, independent of the UI refresh rate
#define BANNER_BLINK_MS			400

// =======================================================================
// Runtime state
// =======================================================================

typedef enum {
	BANNER_HIDDEN,
	BANNER_DRAW,
	BANNER_VISIBLE,
	BANNER_BLINK,
	BANNER_FOOTER
} BannerPhase;

enum {
	STEP_EDGE, STEP_FILL,
	STEP_PRIMARY_0, STEP_PRIMARY_1,
	STEP_SECONDARY_0, STEP_SECONDARY_1,
	STEP_FOOTER
};

typedef struct {
	char		primary[BANNER_QUEUE][BANNER_PRIMARY_LENGTH];
	char		secondary[BANNER_QUEUE][BANNER_SECONDARY_LENGTH];
	Banner_Severity	severity[BANNER_QUEUE];
	char		lines[BANNER_PRIMARY_LINES + BANNER_SECONDARY_LINES][BANNER_SECONDARY_LENGTH];
	uint8_t		count;			// Queued messages
	uint8_t		current;		// Message on screen
	uint8_t		drawn_count;	// Number of messages shown in the footer
	uint8_t		primary_lines;	// Lines taken by the current primary text
	uint8_t		secondary_lines;
	BannerPhase	phase;
	bool		frame;			// The box itself must be drawn again
	uint8_t		step;
	uint8_t		footer_step;
	uint8_t		blink_step;
	bool		blink_on;
	uint32_t	blink_at_ms;
} BannerContext;

static BannerContext banner;

// =======================================================================
// Text layout
// =======================================================================

static const char* Line(uint8_t first, uint8_t index, uint8_t count) {
	if (index >= count) {
		return "";
	}
	return banner.lines[first + index];
}

// Split the text into lines that fit the inner width, breaking between words
static uint8_t Wrap(const char *text, FontId font, uint8_t first, uint8_t max_lines) {
	uint8_t line = 0;
	const char *rest = text;

	while (*rest != '\0') {
		if (line == max_lines) {
			// The message is longer than the box can hold
			Error_Handler();
			return line;
		}

		char probe[BANNER_SECONDARY_LENGTH];
		uint8_t taken = 0;
		uint8_t last_space = 0;
		while (rest[taken] != '\0') {
			probe[taken] = rest[taken];
			probe[taken + 1] = '\0';

			ST7789_TextSize size;
			if (ST7789_MeasureText(probe, font, &size) != ST7789_OK) {
				Error_Handler();
				return line;
			}
			if (size.width > BANNER_INNER_WIDTH) {
				break;
			}
			if (rest[taken] == ' ') {
				last_space = taken;
			}
			taken++;
		}

		if (taken == 0) {
			// A single character does not fit the box
			Error_Handler();
			return line;
		}
		if (rest[taken] != '\0' && last_space > 0) {
			taken = last_space;
		}

		memcpy(banner.lines[first + line], rest, taken);
		banner.lines[first + line][taken] = '\0';
		line++;

		rest += taken;
		while (*rest == ' ') {
			rest++;
		}
	}
	return line;
}

static void StartDraw(bool frame) {
	banner.primary_lines = Wrap(banner.primary[banner.current], BANNER_PRIMARY_FONT, 0, BANNER_PRIMARY_LINES);
	banner.secondary_lines = Wrap(banner.secondary[banner.current], BANNER_SECONDARY_FONT,
		BANNER_PRIMARY_LINES, BANNER_SECONDARY_LINES);
	banner.frame = frame;
	banner.step = 0;
	banner.footer_step = 0;
	banner.phase = BANNER_DRAW;
}

// =======================================================================
// Rendering
// =======================================================================

static void WriteLine(uint16_t y, const char *text, FontId font, uint16_t color) {
	ST7789_WriteTextField(BANNER_INNER_X, y, BANNER_INNER_WIDTH, text, font,
		ST7789_TEXT_CENTER, color, BANNER_FILL_COLOR);
}

// Footer counter and arrows, one drawing call for each invocation
static bool FooterStep(void) {
	switch (banner.footer_step) {
		case 0: {
			char footer[16];
			footer[0] = '\0';
			if (banner.count > 1) {
				snprintf(footer, sizeof(footer), "%u / %u",
					(unsigned)banner.current + 1, (unsigned)banner.count);
			}
			banner.drawn_count = banner.count;
			WriteLine(BANNER_FOOTER_Y, footer, BANNER_FOOTER_FONT, BANNER_FOOTER_COLOR);
			break;
		}

		case 1: {
			const char *arrow = "";
			if (banner.current > 0) {
				arrow = "<";
			}
			ST7789_WriteTextField(BANNER_INNER_X, BANNER_FOOTER_Y, BANNER_ARROW_WIDTH, arrow,
				BANNER_FOOTER_FONT, ST7789_TEXT_LEFT, BANNER_FOOTER_COLOR, BANNER_FILL_COLOR);
			break;
		}

		case 2: {
			const char *arrow = "";
			if (banner.current + 1 < banner.count) {
				arrow = ">";
			}
			ST7789_WriteTextField(BANNER_INNER_X + BANNER_INNER_WIDTH - BANNER_ARROW_WIDTH,
				BANNER_FOOTER_Y, BANNER_ARROW_WIDTH, arrow,
				BANNER_FOOTER_FONT, ST7789_TEXT_RIGHT, BANNER_FOOTER_COLOR, BANNER_FILL_COLOR);
			break;
		}

		default:
			banner.footer_step = 0;
			return true;
	}

	banner.footer_step++;
	return false;
}

static uint16_t BorderColor(Banner_Severity severity) {
	if (severity == BANNER_WARNING) {
		return UI_WARNING_COLOR;
	}
	return BANNER_BORDER_ON_COLOR;
}

static void DrawStep(void) {
	while (true) {
		if (ST7789_GetState() != ST7789_STATE_IDLE) {
			return;
		}

		switch (banner.step) {
			case STEP_EDGE:
				if (!banner.frame) {
					banner.step++;
					continue;
				}
				ST7789_DrawFilledRectangle(BANNER_X, BANNER_Y, BANNER_WIDTH, BANNER_HEIGHT,
					BorderColor(banner.severity[banner.current]));
				break;

			case STEP_FILL:
				if (!banner.frame) {
					banner.step++;
					continue;
				}
				ST7789_DrawFilledRectangle(BANNER_X + BANNER_BORDER, BANNER_Y + BANNER_BORDER,
					BANNER_WIDTH - 2 * BANNER_BORDER, BANNER_HEIGHT - 2 * BANNER_BORDER,
					BANNER_FILL_COLOR);
				break;

			case STEP_PRIMARY_0:
				WriteLine(BANNER_PRIMARY_Y, Line(0, 0, banner.primary_lines),
					BANNER_PRIMARY_FONT, BANNER_PRIMARY_COLOR);
				break;

			case STEP_PRIMARY_1:
				WriteLine(BANNER_PRIMARY_Y + BANNER_PRIMARY_LINE_H, Line(0, 1, banner.primary_lines),
					BANNER_PRIMARY_FONT, BANNER_PRIMARY_COLOR);
				break;

			case STEP_SECONDARY_0:
				WriteLine(BANNER_SECONDARY_Y, Line(BANNER_PRIMARY_LINES, 0, banner.secondary_lines),
					BANNER_SECONDARY_FONT, BANNER_SECONDARY_COLOR);
				break;

			case STEP_SECONDARY_1:
				WriteLine(BANNER_SECONDARY_Y + BANNER_SECONDARY_LINE_H,
					Line(BANNER_PRIMARY_LINES, 1, banner.secondary_lines),
					BANNER_SECONDARY_FONT, BANNER_SECONDARY_COLOR);
				break;

			case STEP_FOOTER:
				if (!FooterStep()) {
					return;
				}
				break;

			default:
				banner.phase = BANNER_VISIBLE;
				banner.blink_at_ms = HAL_GetTick();
				return;
		}

		banner.step++;
		return;
	}
}

static void BlinkStep(void) {
	uint16_t color = BANNER_BORDER_OFF_COLOR;
	if (banner.blink_on) {
		color = BorderColor(banner.severity[banner.current]);
	}

	switch (banner.blink_step) {
		case 0:
			ST7789_DrawFilledRectangle(BANNER_X, BANNER_Y, BANNER_WIDTH, BANNER_BORDER, color);
			break;
		case 1:
			ST7789_DrawFilledRectangle(BANNER_X, BANNER_Y + BANNER_HEIGHT - BANNER_BORDER,
				BANNER_WIDTH, BANNER_BORDER, color);
			break;
		case 2:
			ST7789_DrawFilledRectangle(BANNER_X, BANNER_Y + BANNER_BORDER,
				BANNER_BORDER, BANNER_HEIGHT - 2 * BANNER_BORDER, color);
			break;
		case 3:
			ST7789_DrawFilledRectangle(BANNER_X + BANNER_WIDTH - BANNER_BORDER, BANNER_Y + BANNER_BORDER,
				BANNER_BORDER, BANNER_HEIGHT - 2 * BANNER_BORDER, color);
			break;
		default:
			banner.phase = BANNER_VISIBLE;
			return;
	}
	banner.blink_step++;
}

// =======================================================================
// Public API
// =======================================================================

void Banner_Show(Banner_Severity severity, const char *primary, const char *secondary) {
	// The primary text is mandatory
	if (primary == NULL || primary[0] == '\0') {
		Error_Handler();
		return;
	}
	if (	(strlen(primary) >= BANNER_PRIMARY_LENGTH)							||
			(secondary != NULL && strlen(secondary) >= BANNER_SECONDARY_LENGTH)) {
		Error_Handler();
		return;
	}

	// A full queue keeps the messages already waiting
	if (banner.count == BANNER_QUEUE) {
		return;
	}

	// Errors are queued before warnings
	uint8_t slot = banner.count;
	if (severity == BANNER_ERROR) {
		slot = 0;
		while (slot < banner.count && banner.severity[slot] != BANNER_WARNING) {
			slot++;
		}
	}
	for (uint8_t i = banner.count; i > slot; i--) {
		strcpy(banner.primary[i], banner.primary[i - 1]);
		strcpy(banner.secondary[i], banner.secondary[i - 1]);
		banner.severity[i] = banner.severity[i - 1];
	}
	banner.severity[slot] = severity;
	strcpy(banner.primary[slot], primary);
	banner.secondary[slot][0] = '\0';
	if (secondary != NULL) {
		strcpy(banner.secondary[slot], secondary);
	}
	if (banner.phase != BANNER_HIDDEN && slot <= banner.current) {
		banner.current++;
	}
	banner.count++;

	if (banner.phase == BANNER_HIDDEN) {
		banner.current = 0;
		StartDraw(true);
	}
}

bool Banner_IsVisible(void) {
	return banner.count != 0;
}

void Banner_Dismiss(void) {
	if (banner.count == 0) {
		return;
	}

	for (uint8_t i = banner.current; i + 1 < banner.count; i++) {
		strcpy(banner.primary[i], banner.primary[i + 1]);
		strcpy(banner.secondary[i], banner.secondary[i + 1]);
		banner.severity[i] = banner.severity[i + 1];
	}
	banner.count--;

	if (banner.count == 0) {
		banner.phase = BANNER_HIDDEN;
		return;
	}
	if (banner.current >= banner.count) {
		banner.current = banner.count - 1;
	}
	StartDraw(false);
}

void Banner_Next(void) {
	if (banner.phase == BANNER_HIDDEN || banner.current + 1 >= banner.count) {
		return;
	}
	banner.current++;
	StartDraw(false);
}

void Banner_Previous(void) {
	if (banner.phase == BANNER_HIDDEN || banner.current == 0) {
		return;
	}
	banner.current--;
	StartDraw(false);
}

void Banner_Process(void) {
	if (ST7789_GetState() != ST7789_STATE_IDLE) {
		return;
	}

	switch (banner.phase) {
		case BANNER_DRAW:
			DrawStep();
			break;

		case BANNER_VISIBLE:
			if (banner.drawn_count != banner.count) {
				// A new message joined the queue: update counter and arrows only
				banner.footer_step = 0;
				banner.phase = BANNER_FOOTER;
			} else if ((uint32_t)(HAL_GetTick() - banner.blink_at_ms) >= BANNER_BLINK_MS) {
				banner.blink_on = !banner.blink_on;
				banner.blink_at_ms = HAL_GetTick();
				banner.blink_step = 0;
				banner.phase = BANNER_BLINK;
			}
			break;

		case BANNER_BLINK:
			BlinkStep();
			break;

		case BANNER_FOOTER:
			if (FooterStep()) {
				// Complete the border update left pending by the footer redraw
				banner.blink_step = 0;
				banner.phase = BANNER_BLINK;
			}
			break;

		default:
			break;
	}
}

bool Banner_NeedsProcess(void) {
	switch (banner.phase) {
		case BANNER_DRAW:
		case BANNER_BLINK:
		case BANNER_FOOTER:
			return true;
		case BANNER_VISIBLE:
			if (banner.drawn_count != banner.count) {
				return true;
			}
			return (uint32_t)(HAL_GetTick() - banner.blink_at_ms) >= BANNER_BLINK_MS;
		default:
			return false;
	}
}
