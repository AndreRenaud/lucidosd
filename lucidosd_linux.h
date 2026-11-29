// Linux backends for LucidOSD. lucidosd_linux.c implements the public API:
// it checks the arguments, keeps the text on the screen, runs the display
// timeout and serialises all calls, then forwards to the backend chosen at
// lucidosd_create() time. Not part of the public API.
//
// Backend functions are only called with valid arguments (a non-NULL
// message that is valid UTF-8, a font size above zero) and never at the
// same time as another backend call. Offsets are in logical pixels;
// monitor is a value for lucidosd_set_monitor().
#ifndef LUCIDOSD_LINUX_H
#define LUCIDOSD_LINUX_H

#include "lucidosd.h"

// X11 (also works under XWayland)
struct lucidosd_x11;
int lucidosd_x11_create(struct lucidosd_x11 **osd, uint32_t color,
                        const char *font_name, double font_size);
int lucidosd_x11_show(struct lucidosd_x11 *osd, const char *message,
                      lucidosd_position_t pos, int offset_x, int offset_y,
                      int monitor);
void lucidosd_x11_hide(struct lucidosd_x11 *osd);
int lucidosd_x11_set_color(struct lucidosd_x11 *osd, uint32_t color);
int lucidosd_x11_set_font(struct lucidosd_x11 *osd, const char *font_name,
                          double font_size);
int lucidosd_x11_monitor_count(struct lucidosd_x11 *osd);
void lucidosd_x11_destroy(struct lucidosd_x11 *osd);

#ifdef LUCIDOSD_WAYLAND
// Native Wayland, using the wlr-layer-shell protocol. lucidosd_wayland_create
// returns -6 if there is no Wayland display or it lacks layer-shell.
struct lucidosd_wayland;
int lucidosd_wayland_create(struct lucidosd_wayland **osd, uint32_t color,
                            const char *font_name, double font_size);
int lucidosd_wayland_show(struct lucidosd_wayland *osd, const char *message,
                          lucidosd_position_t pos, int offset_x, int offset_y,
                          int monitor);
void lucidosd_wayland_hide(struct lucidosd_wayland *osd);
int lucidosd_wayland_set_color(struct lucidosd_wayland *osd, uint32_t color);
int lucidosd_wayland_set_font(struct lucidosd_wayland *osd,
                              const char *font_name, double font_size);
int lucidosd_wayland_monitor_count(struct lucidosd_wayland *osd);
void lucidosd_wayland_destroy(struct lucidosd_wayland *osd);
#endif

#endif
