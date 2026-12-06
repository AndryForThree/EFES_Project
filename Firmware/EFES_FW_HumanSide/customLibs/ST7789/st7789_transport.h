#ifndef ST7789_TRANSPORT_H
#define ST7789_TRANSPORT_H

#include "st7789_config.h"
#include <stdbool.h>
#include <stddef.h>

/* Internal transport API. The drawing layer owns transaction sequencing */
void ST7789_TransportInit(void);
void ST7789_TransportCommand(uint8_t command);
void ST7789_TransportData(const uint8_t *data, size_t bytes);
void ST7789_TransportBeginPixels(void);
void ST7789_TransportStartDMA(const uint8_t *data, uint16_t bytes);
void ST7789_TransportPixelsBlocking(const uint8_t *data, uint16_t bytes);
void ST7789_TransportEndPixels(void);
bool ST7789_TransportIsIdle(void);

// Release the pixel buffer from the main loop once SPI is idle
bool ST7789_TransportDMAFinished(void);
void ST7789_TransportFinishDMA(void);

#endif
