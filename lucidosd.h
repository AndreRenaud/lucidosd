#ifndef LUCIDOSD_H
#define LUCIDOSD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    OSD_TOP_LEFT,
    OSD_TOP_CENTER,
    OSD_TOP_RIGHT,
    OSD_MIDDLE_LEFT,
    OSD_MIDDLE_CENTER,
    OSD_MIDDLE_RIGHT,
    OSD_BOTTOM_LEFT,
    OSD_BOTTOM_CENTER,
    OSD_BOTTOM_RIGHT
} lucidosd_position_t;

// lucidosd_init initializes the LucidOSD system with the specified color,
// font, and size.
// @param color The color to use for the OSD text (RGBA format).
// @param font_name The name of the font to use (e.g., "Monaco").
// @param font_size The size of the font in logical pixels (points on
// macOS), scaled automatically for HiDPI screens.
// @return 0 on success, negative value on error (e.g., -1 if already
// initialized).
int lucidosd_init(uint32_t color, const char *font_name, double font_size);

// lucidosd_cleanup cleans up the LucidOSD system, releasing any resources
// used. This should be called when the application is exiting or no longer
// needs the OSD. All lucidosd functions will return an error after this call.
int lucidosd_cleanup(void);

// lucidosd_text displays a message on the screen at the specified position.
// The message replaces the current text. Use '\n' for more than one line.
// @param message The message to display (UTF-8).
// @param pos The position on the screen where the message will be displayed.
// @param duration_ms The duration in milliseconds for which the message will
// be displayed (currently ignored - displays until changed).
// @return 0 on success, negative value on error.
int lucidosd_text(const char *message, lucidosd_position_t pos,
                  int duration_ms);

// lucidosd_bar displays a progress bar on the screen.
// Not implemented: no backend defines this function, so a call to it does
// not link.
// @param value The value to display (0.0 to 1.0).
// @param pos The position on the screen where the bar will be displayed.
// @param duration_ms The duration in milliseconds for which the bar will be
// displayed.
// @return 0 on success, negative value on error.
int lucidosd_bar(double value, lucidosd_position_t pos, int duration_ms);

#ifdef __cplusplus
}
#endif

#endif
