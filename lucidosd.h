// LucidOSD: on-screen display text for macOS, Windows, X11 and Wayland.
//
// Return values: see lucidosd_result_t.
//
// Threads: all functions may be called from any thread, for any OSD; calls
// for one OSD run one at a time. On macOS, AppKit runs only on the main
// thread: lucidosd_create() and lucidosd_destroy() called on another thread
// need the application's event loop ([NSApp run]), or they return
// LUCIDOSD_ERROR_NOT_MAIN_THREAD. The
// other functions queue the change to the main thread and return at once.
// A display timeout removes the text on time, even when the main thread is
// busy.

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

// The result of a function: LUCIDOSD_OK (0), or an error (below 0)
typedef enum {
    LUCIDOSD_OK = 0,
    LUCIDOSD_ERROR_NULL_OSD = -1, // The OSD is NULL
    // An argument is NULL or out of range: e.g. a font name or message is
    // NULL, a font size is 0 or less, an offset is less than 0
    LUCIDOSD_ERROR_INVALID_ARGUMENT = -2,
    LUCIDOSD_ERROR_INVALID_UTF8 = -3, // The message or label is not UTF-8
    // The display, window, font, drawing or memory allocation failed
    LUCIDOSD_ERROR_SYSTEM = -4,
    // macOS: lucidosd_create() or lucidosd_destroy() on a thread other than
    // the main thread, without the application's event loop (see above)
    LUCIDOSD_ERROR_NOT_MAIN_THREAD = -5,
} lucidosd_result_t;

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
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_create(lucidosd_t **osd, uint32_t color,
                                  const char *font_name, double font_size);

// lucidosd_destroy removes the OSD from the screen and releases its
// resources. The OSD must not be used after this call.
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_destroy(lucidosd_t *osd);

// lucidosd_text displays a message on the screen at the specified position.
// The message replaces the current text. Use '\n' for more than one line.
// @param osd The OSD.
// @param message The message to display (UTF-8).
// @param pos The position on the screen where the message will be displayed.
// @param duration_ms The time in milliseconds after which the message is
// removed from the screen, or 0 to show it until it is replaced.
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_text(lucidosd_t *osd, const char *message,
                                lucidosd_position_t pos, int duration_ms);

// lucidosd_set_color changes the color of the text (RGBA format). Text that
// is on the screen is drawn again in the new color.
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_set_color(lucidosd_t *osd, uint32_t color);

// lucidosd_set_font changes the font and its size (in logical pixels). Text
// that is on the screen is drawn again with the new font.
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_set_font(lucidosd_t *osd, const char *font_name,
                                    double font_size);

// lucidosd_set_offset changes the distance (in logical pixels) between the
// OSD and the edges of the screen's work area: x from the left or right
// edge, y from the top or bottom edge. A centred axis ignores its offset.
// The default is LUCIDOSD_DEFAULT_OFFSET for both. Text that is on the
// screen moves immediately.
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_set_offset(lucidosd_t *osd, int x, int y);

// Special values for lucidosd_set_monitor()
#define LUCIDOSD_MONITOR_PRIMARY (-1) // The primary monitor (the default)
#define LUCIDOSD_MONITOR_POINTER (-2) // The monitor with the mouse pointer

// lucidosd_set_monitor chooses the monitor that shows the OSD: an index
// from 0 to lucidosd_monitor_count() - 1, LUCIDOSD_MONITOR_PRIMARY or
// LUCIDOSD_MONITOR_POINTER. The indexes go from left to right, then from
// top to bottom. The monitor is chosen each time the text is drawn; if
// there is no monitor with the index then, the primary monitor is used.
// Text that is on the screen moves immediately.
// On Wayland there is no primary monitor and the pointer position is not
// known: for both values, the compositor chooses the monitor (usually the
// one with the focus).
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_set_monitor(lucidosd_t *osd, int monitor);

// lucidosd_monitor_count returns the number of monitors, or an error (a
// lucidosd_result_t, below 0).
int lucidosd_monitor_count(lucidosd_t *osd);

// lucidosd_bar displays a bar (e.g. a volume level), with an optional label
// on its left. It replaces the current text or bar, in the same way as
// lucidosd_text(), and uses the OSD's colour and font: the bar is as high as
// half a line of text, and 8 lines long.
// @param osd The OSD.
// @param label The label (UTF-8, e.g. "Volume"), or NULL for none.
// @param value How full the bar is, from 0.0 to 1.0 (other values are
// clamped).
// @param pos The position on the screen where the bar will be displayed.
// @param duration_ms As for lucidosd_text().
// @return LUCIDOSD_OK, or an error.
lucidosd_result_t lucidosd_bar(lucidosd_t *osd, const char *label,
                               double value, lucidosd_position_t pos,
                               int duration_ms);

#ifdef __cplusplus
}
#endif

#endif
