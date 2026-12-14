#ifndef BANNER_H
#define BANNER_H

#include <stdbool.h>
#include <stdint.h>

// =======================================================================
// Banner — EFES HumanSide
// -----------------------------------------------------------------------
// Modal alert box drawn over the current page. While it is visible the
// pages stop drawing and only OK, LEFT, RIGHT and MODE are handled.
// Queue a message only when the event starts, never on every loop: the
// box stays until the user closes it with OK.
// =======================================================================

// Queue one message. The primary text is mandatory, the secondary one is
// optional (NULL for none). The messages are shown one at a time
void Banner_Show(const char *primary, const char *secondary);

// Is a message on screen or waiting to be drawn?
bool Banner_IsVisible(void);

// Close the message on screen and show the next queued one
void Banner_Dismiss(void);

// Move the selection inside the queue
void Banner_Next(void);
void Banner_Previous(void);

// Rendering and blinking, advanced by the UI when the display is free
void Banner_Process(void);
bool Banner_NeedsProcess(void);

#endif
