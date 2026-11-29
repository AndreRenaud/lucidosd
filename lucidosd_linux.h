// Linux backends for LucidOSD. lucidosd_linux.c implements the public API:
// it checks the arguments, keeps the text on the screen, runs the display
// timeout and serialises all calls, then forwards to the backend chosen at
// lucidosd_create() time. Not part of the public API.
//
// Backend functions are only called with valid arguments (a non-NULL
// message that is valid UTF-8, a font size above zero) and never at the
// same time as another backend call. Offsets are in logical pixels;
// monitor is a value for lucidosd_set_monitor(). show() draws a bar after
// the message (its label) if bar is 0 to 1, and only the message if bar is
// LUCIDOSD_NO_BAR.
#ifndef LUCIDOSD_LINUX_H
#define LUCIDOSD_LINUX_H

#include "lucidosd.h"

struct lucidosd_impl; // A backend's own OSD

// create() result: the backend can't be used here. Not a public result.
#define LUCIDOSD_BACKEND_UNAVAILABLE (-6)

struct lucidosd_backend {
    // Return LUCIDOSD_OK or an error (lucidosd_result_t). create() returns
    // LUCIDOSD_BACKEND_UNAVAILABLE if there is no display (or on Wayland, no
    // layer-shell)
    int (*create)(struct lucidosd_impl **osd, uint32_t color,
                  const char *font_name, double font_size);
    int (*show)(struct lucidosd_impl *osd, const char *message, double bar,
                lucidosd_position_t pos, int offset_x, int offset_y,
                int monitor);
    void (*hide)(struct lucidosd_impl *osd);
    int (*set_color)(struct lucidosd_impl *osd, uint32_t color);
    int (*set_font)(struct lucidosd_impl *osd, const char *font_name,
                    double font_size);
    int (*monitor_count)(struct lucidosd_impl *osd);
    void (*destroy)(struct lucidosd_impl *osd);
};

extern const struct lucidosd_backend lucidosd_x11; // Also under XWayland
#ifdef LUCIDOSD_WAYLAND
extern const struct lucidosd_backend lucidosd_wayland; // wlr-layer-shell
#endif

#endif
