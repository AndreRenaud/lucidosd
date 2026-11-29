// Linux backends for LucidOSD. lucidosd_linux.c implements the public API
// and forwards to the backend chosen at lucidosd_init() time. Not part of
// the public API.
#ifndef LUCIDOSD_LINUX_H
#define LUCIDOSD_LINUX_H

#include "lucidosd.h"

// X11 (also works under XWayland). Each backend serialises its own calls.
int lucidosd_x11_init(uint32_t color, const char *font_name,
                      double font_size);
int lucidosd_x11_text(const char *message, lucidosd_position_t pos);
int lucidosd_x11_cleanup(void);

#ifdef LUCIDOSD_WAYLAND
// Native Wayland, using the wlr-layer-shell protocol. lucidosd_wayland_init
// returns -6 if there is no Wayland display or it lacks layer-shell.
int lucidosd_wayland_init(uint32_t color, const char *font_name,
                          double font_size);
int lucidosd_wayland_text(const char *message, lucidosd_position_t pos);
int lucidosd_wayland_cleanup(void);
#endif

#endif
