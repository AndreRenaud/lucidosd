// Linux front end for LucidOSD: picks the Wayland or X11 backend for each
// OSD, and implements the parts of the API that all Linux backends share.
//
// With WAYLAND_DISPLAY set, the native Wayland backend is used if the
// compositor supports the wlr-layer-shell protocol (sway, Hyprland, KDE,
// and other wlroots-based compositors). Otherwise - including compositors
// without layer-shell such as GNOME, via XWayland - the X11 backend is
// used. LUCIDOSD_BACKEND=x11 or LUCIDOSD_BACKEND=wayland forces a backend.
//
// Threading: all functions may be called from any thread. One mutex
// serialises every backend call, for all OSDs (Xlib and Xft keep global
// state, so independent connections still must not be used concurrently).
// Each OSD with a display timeout has a timer thread that removes the text
// when the timeout expires.

#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <fontconfig/fontconfig.h>

#include "lucidosd_linux.h"

enum backend { BACKEND_X11, BACKEND_WAYLAND };

struct lucidosd {
    enum backend backend;
    void *impl; // struct lucidosd_x11 or struct lucidosd_wayland

    // The text on the screen, so it can be drawn again after a change
    char *text;
    lucidosd_position_t pos;
    int visible;
    int offset_x, offset_y;
    int monitor;

    // Display timeout
    pthread_t timer;
    int timer_started;
    pthread_cond_t timer_cond;
    struct timespec deadline; // CLOCK_MONOTONIC
    int deadline_set;
    int quit;
};

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

// --- Backend dispatch (called with g_lock held) ----------------------------

static int backend_show(struct lucidosd *osd, const char *message,
                        lucidosd_position_t pos)
{
#ifdef LUCIDOSD_WAYLAND
    if (osd->backend == BACKEND_WAYLAND) {
        return lucidosd_wayland_show(osd->impl, message, pos, osd->offset_x,
                                     osd->offset_y, osd->monitor);
    }
#endif
    return lucidosd_x11_show(osd->impl, message, pos, osd->offset_x,
                             osd->offset_y, osd->monitor);
}

static void backend_hide(struct lucidosd *osd)
{
#ifdef LUCIDOSD_WAYLAND
    if (osd->backend == BACKEND_WAYLAND) {
        lucidosd_wayland_hide(osd->impl);
        return;
    }
#endif
    lucidosd_x11_hide(osd->impl);
}

static int backend_set_color(struct lucidosd *osd, uint32_t color)
{
#ifdef LUCIDOSD_WAYLAND
    if (osd->backend == BACKEND_WAYLAND) {
        return lucidosd_wayland_set_color(osd->impl, color);
    }
#endif
    return lucidosd_x11_set_color(osd->impl, color);
}

static int backend_set_font(struct lucidosd *osd, const char *font_name,
                            double font_size)
{
#ifdef LUCIDOSD_WAYLAND
    if (osd->backend == BACKEND_WAYLAND) {
        return lucidosd_wayland_set_font(osd->impl, font_name, font_size);
    }
#endif
    return lucidosd_x11_set_font(osd->impl, font_name, font_size);
}

static int backend_monitor_count(struct lucidosd *osd)
{
#ifdef LUCIDOSD_WAYLAND
    if (osd->backend == BACKEND_WAYLAND) {
        return lucidosd_wayland_monitor_count(osd->impl);
    }
#endif
    return lucidosd_x11_monitor_count(osd->impl);
}

static void backend_destroy(struct lucidosd *osd)
{
#ifdef LUCIDOSD_WAYLAND
    if (osd->backend == BACKEND_WAYLAND) {
        lucidosd_wayland_destroy(osd->impl);
        return;
    }
#endif
    lucidosd_x11_destroy(osd->impl);
}

// Draws the text on the screen again after a change, if there is any
static int redraw(struct lucidosd *osd)
{
    return osd->visible ? backend_show(osd, osd->text, osd->pos) : 0;
}

// --- Display timeout -------------------------------------------------------

static int before(const struct timespec *a, const struct timespec *b)
{
    return a->tv_sec < b->tv_sec ||
           (a->tv_sec == b->tv_sec && a->tv_nsec < b->tv_nsec);
}

// Removes the text when the deadline passes. Runs until the OSD is destroyed.
static void *timer_thread(void *arg)
{
    struct lucidosd *osd = arg;
    pthread_mutex_lock(&g_lock);
    while (!osd->quit) {
        if (!osd->deadline_set) {
            pthread_cond_wait(&osd->timer_cond, &g_lock);
            continue;
        }
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (before(&now, &osd->deadline)) {
            pthread_cond_timedwait(&osd->timer_cond, &g_lock, &osd->deadline);
            continue;
        }
        osd->deadline_set = 0;
        if (osd->visible) {
            backend_hide(osd);
            osd->visible = 0;
        }
    }
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

// Sets (duration_ms > 0) or clears the display timeout. Returns 0 if the
// timer thread can't be started.
static int set_timeout(struct lucidosd *osd, int duration_ms)
{
    if (duration_ms <= 0) {
        osd->deadline_set = 0;
        return 1;
    }
    if (!osd->timer_started) {
        if (pthread_create(&osd->timer, NULL, timer_thread, osd) != 0) {
            return 0;
        }
        osd->timer_started = 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &osd->deadline);
    osd->deadline.tv_sec += duration_ms / 1000;
    osd->deadline.tv_nsec += (long)(duration_ms % 1000) * 1000000L;
    if (osd->deadline.tv_nsec >= 1000000000L) {
        osd->deadline.tv_sec++;
        osd->deadline.tv_nsec -= 1000000000L;
    }
    osd->deadline_set = 1;
    pthread_cond_signal(&osd->timer_cond);
    return 1;
}

// --- Public API ------------------------------------------------------------

static int create_backend(struct lucidosd *osd, uint32_t color,
                          const char *font_name, double font_size)
{
    const char *forced = getenv("LUCIDOSD_BACKEND");
    int force_x11 = forced && strcmp(forced, "x11") == 0;
    int force_wayland = forced && strcmp(forced, "wayland") == 0;

#ifdef LUCIDOSD_WAYLAND
    if (!force_x11 && (force_wayland || getenv("WAYLAND_DISPLAY"))) {
        struct lucidosd_wayland *impl = NULL;
        int ret = lucidosd_wayland_create(&impl, color, font_name, font_size);
        if (ret == 0) {
            osd->backend = BACKEND_WAYLAND;
            osd->impl = impl;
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

    struct lucidosd_x11 *impl = NULL;
    int ret = lucidosd_x11_create(&impl, color, font_name, font_size);
    if (ret == 0) {
        osd->backend = BACKEND_X11;
        osd->impl = impl;
    }
    return ret;
}

int lucidosd_create(lucidosd_t **result, uint32_t color,
                    const char *font_name, double font_size)
{
    if (!result) {
        return -1;
    }
    *result = NULL;
    if (!font_name) {
        return -2; // Invalid font name
    }
    if (font_size <= 0) {
        return -3; // Invalid font size
    }

    struct lucidosd *osd = calloc(1, sizeof(*osd));
    if (!osd) {
        return -4;
    }
    osd->offset_x = osd->offset_y = LUCIDOSD_DEFAULT_OFFSET;
    osd->monitor = LUCIDOSD_MONITOR_PRIMARY;

    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    int cond_ok = pthread_cond_init(&osd->timer_cond, &attr) == 0;
    pthread_condattr_destroy(&attr);
    if (!cond_ok) {
        free(osd);
        return -4;
    }

    pthread_mutex_lock(&g_lock);
    int ret = create_backend(osd, color, font_name, font_size);
    pthread_mutex_unlock(&g_lock);
    if (ret != 0) {
        pthread_cond_destroy(&osd->timer_cond);
        free(osd);
        return ret;
    }
    *result = osd;
    return 0;
}

int lucidosd_destroy(lucidosd_t *osd)
{
    if (!osd) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    osd->quit = 1;
    pthread_cond_signal(&osd->timer_cond);
    pthread_mutex_unlock(&g_lock);
    if (osd->timer_started) {
        pthread_join(osd->timer, NULL);
    }

    pthread_mutex_lock(&g_lock);
    backend_destroy(osd);
    pthread_mutex_unlock(&g_lock);

    pthread_cond_destroy(&osd->timer_cond);
    free(osd->text);
    free(osd);
    return 0;
}

int lucidosd_text(lucidosd_t *osd, const char *message,
                  lucidosd_position_t pos, int duration_ms)
{
    if (!osd) {
        return -1;
    }
    if (!message) {
        return -2; // Invalid message
    }
    int nchar, wchar;
    if (!FcUtf8Len((const FcChar8 *)message, (int)strlen(message), &nchar,
                   &wchar)) {
        return -3; // Not valid UTF-8
    }
    char *copy = strdup(message);
    if (!copy) {
        return -4;
    }

    pthread_mutex_lock(&g_lock);
    int ret = backend_show(osd, message, pos);
    if (ret == 0) {
        free(osd->text);
        osd->text = copy;
        copy = NULL;
        osd->pos = pos;
        osd->visible = 1;
        if (!set_timeout(osd, duration_ms)) {
            backend_hide(osd);
            osd->visible = 0;
            ret = -4;
        }
    }
    pthread_mutex_unlock(&g_lock);
    free(copy);
    return ret;
}

int lucidosd_set_color(lucidosd_t *osd, uint32_t color)
{
    if (!osd) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    int ret = backend_set_color(osd, color);
    if (ret == 0) {
        ret = redraw(osd);
    }
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_set_font(lucidosd_t *osd, const char *font_name,
                      double font_size)
{
    if (!osd) {
        return -1;
    }
    if (!font_name) {
        return -2; // Invalid font name
    }
    if (font_size <= 0) {
        return -3; // Invalid font size
    }
    pthread_mutex_lock(&g_lock);
    int ret = backend_set_font(osd, font_name, font_size);
    if (ret == 0) {
        ret = redraw(osd);
    }
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_set_offset(lucidosd_t *osd, int x, int y)
{
    if (!osd) {
        return -1;
    }
    if (x < 0 || y < 0) {
        return -2; // Invalid offset
    }
    pthread_mutex_lock(&g_lock);
    osd->offset_x = x;
    osd->offset_y = y;
    int ret = redraw(osd);
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_set_monitor(lucidosd_t *osd, int monitor)
{
    if (!osd) {
        return -1;
    }
    if (monitor < LUCIDOSD_MONITOR_POINTER) {
        return -2; // Invalid monitor
    }
    pthread_mutex_lock(&g_lock);
    osd->monitor = monitor;
    int ret = redraw(osd);
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_monitor_count(lucidosd_t *osd)
{
    if (!osd) {
        return -1;
    }
    pthread_mutex_lock(&g_lock);
    int ret = backend_monitor_count(osd);
    pthread_mutex_unlock(&g_lock);
    return ret;
}
