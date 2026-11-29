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

// An OSD: one window of text. An application can have more than one.
typedef struct lucidosd lucidosd_t;

// The default distance (in logical pixels) between the OSD and the edges of
// the screen's work area. See lucidosd_set_offset().
#define LUCIDOSD_DEFAULT_OFFSET 50

// lucidosd_create creates an OSD with the specified color, font, and size.
// Nothing is shown until lucidosd_text() is called.
// @param osd Receives the new OSD.
// @param color The color of the text (RGBA format, e.g. 0xFF0000FF).
// @param font_name The name of the font to use (e.g., "Monaco").
// @param font_size The size of the font in logical pixels (points on
// macOS), scaled automatically for HiDPI screens.
// @return 0 on success, negative value on error.
int lucidosd_create(lucidosd_t **osd, uint32_t color, const char *font_name,
                    double font_size);

// lucidosd_destroy removes the OSD from the screen and releases its
// resources. The OSD must not be used after this call.
// @return 0 on success, negative value on error.
int lucidosd_destroy(lucidosd_t *osd);

// lucidosd_text displays a message on the screen at the specified position.
// The message replaces the current text. Use '\n' for more than one line.
// @param osd The OSD.
// @param message The message to display (UTF-8).
// @param pos The position on the screen where the message will be displayed.
// @param duration_ms The time in milliseconds after which the message is
// removed from the screen, or 0 to show it until it is replaced.
// @return 0 on success, negative value on error.
int lucidosd_text(lucidosd_t *osd, const char *message,
                  lucidosd_position_t pos, int duration_ms);

// lucidosd_set_color changes the color of the text (RGBA format). Text that
// is on the screen is drawn again in the new color.
// @return 0 on success, negative value on error.
int lucidosd_set_color(lucidosd_t *osd, uint32_t color);

// lucidosd_set_font changes the font and its size (in logical pixels). Text
// that is on the screen is drawn again with the new font.
// @return 0 on success, negative value on error.
int lucidosd_set_font(lucidosd_t *osd, const char *font_name,
                      double font_size);

// lucidosd_set_offset changes the distance (in logical pixels) between the
// OSD and the edges of the screen's work area: x from the left or right
// edge, y from the top or bottom edge. A centred axis ignores its offset.
// The default is LUCIDOSD_DEFAULT_OFFSET for both. Text that is on the
// screen moves immediately.
// @return 0 on success, negative value on error.
int lucidosd_set_offset(lucidosd_t *osd, int x, int y);

// lucidosd_bar displays a progress bar on the screen.
// Not implemented: no backend defines this function, so a call to it does
// not link.
// @param osd The OSD.
// @param value The value to display (0.0 to 1.0).
// @param pos The position on the screen where the bar will be displayed.
// @param duration_ms The duration in milliseconds for which the bar will be
// displayed.
// @return 0 on success, negative value on error.
int lucidosd_bar(lucidosd_t *osd, double value, lucidosd_position_t pos,
                 int duration_ms);

#ifdef __cplusplus
}
#endif

#endif
