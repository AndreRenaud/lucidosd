// Linux front end for LucidOSD: picks the Wayland or X11 backend.
//
// With WAYLAND_DISPLAY set, the native Wayland backend is used if the
// compositor supports the wlr-layer-shell protocol (sway, Hyprland, KDE,
// and other wlroots-based compositors). Otherwise - including compositors
// without layer-shell such as GNOME, via XWayland - the X11 backend is
// used. LUCIDOSD_BACKEND=x11 or LUCIDOSD_BACKEND=wayland forces a backend.

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include "lucidosd_linux.h"

enum backend { BACKEND_NONE, BACKEND_X11, BACKEND_WAYLAND };

static enum backend g_backend = BACKEND_NONE;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static enum backend current_backend(void)
{
    pthread_mutex_lock(&g_lock);
    enum backend backend = g_backend;
    pthread_mutex_unlock(&g_lock);
    return backend;
}

static int init_locked(uint32_t color, const char *font_name,
                       double font_size)
{
    if (g_backend != BACKEND_NONE) {
        return -1; // Already initialized
    }
    if (!font_name) {
        return -2; // Invalid font name
    }
    if (font_size <= 0) {
        return -3; // Invalid font size
    }

    const char *forced = getenv("LUCIDOSD_BACKEND");
    int force_x11 = forced && strcmp(forced, "x11") == 0;
    int force_wayland = forced && strcmp(forced, "wayland") == 0;

#ifdef LUCIDOSD_WAYLAND
    if (!force_x11 && (force_wayland || getenv("WAYLAND_DISPLAY"))) {
        int ret = lucidosd_wayland_init(color, font_name, font_size);
        if (ret == 0) {
            g_backend = BACKEND_WAYLAND;
            return 0;
        }
        if (ret != -6 || force_wayland) {
            return ret == -6 ? -4 : ret;
        }
        // -6: no usable Wayland display or no layer-shell, so fall back to
        // X11 (XWayland)
    }
#else
    (void)force_x11;
    if (force_wayland) {
        return -4; // Built without Wayland support
    }
#endif

    int ret = lucidosd_x11_init(color, font_name, font_size);
    if (ret == 0) {
        g_backend = BACKEND_X11;
    }
    return ret;
}

int lucidosd_init(uint32_t color, const char *font_name, double font_size)
{
    pthread_mutex_lock(&g_lock);
    int ret = init_locked(color, font_name, font_size);
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_text(const char *message, lucidosd_position_t pos,
                  int duration_ms)
{
    (void)duration_ms; // TODO: not yet implemented

    switch (current_backend()) {
    case BACKEND_X11:
        return lucidosd_x11_text(message, pos);
#ifdef LUCIDOSD_WAYLAND
    case BACKEND_WAYLAND:
        return lucidosd_wayland_text(message, pos);
#endif
    default:
        return -1; // Not initialized
    }
}

int lucidosd_cleanup(void)
{
    pthread_mutex_lock(&g_lock);
    int ret = -1; // Not initialized
    switch (g_backend) {
    case BACKEND_X11:
        ret = lucidosd_x11_cleanup();
        break;
#ifdef LUCIDOSD_WAYLAND
    case BACKEND_WAYLAND:
        ret = lucidosd_wayland_cleanup();
        break;
#endif
    default:
        break;
    }
    if (ret == 0) {
        g_backend = BACKEND_NONE;
    }
    pthread_mutex_unlock(&g_lock);
    return ret;
}
