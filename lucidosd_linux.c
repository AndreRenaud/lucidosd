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

#include "lucidosd_internal.h"
#include "lucidosd_linux.h"

struct lucidosd {
    const struct lucidosd_backend *backend;
    struct lucidosd_impl *impl;

    // The text (and bar) on the screen, to draw again after a change
    char *text;
    double bar;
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

// Serialises all backend calls (with g_lock held from here on)
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static int show(struct lucidosd *osd, const char *message, double bar,
                lucidosd_position_t pos)
{
    return osd->backend->show(osd->impl, message, bar, pos, osd->offset_x,
                              osd->offset_y, osd->monitor);
}

static void hide(struct lucidosd *osd)
{
    if (osd->visible) {
        osd->backend->hide(osd->impl);
        osd->visible = 0;
    }
}

// Draws the text on the screen again after a change, if there is any
static int redraw(struct lucidosd *osd)
{
    return osd->visible ? show(osd, osd->text, osd->bar, osd->pos) : 0;
}

// After a change (ret 0): draws the text again. Unlocks g_lock.
static int redraw_and_unlock(struct lucidosd *osd, int ret)
{
    if (ret == 0) {
        ret = redraw(osd);
    }
    pthread_mutex_unlock(&g_lock);
    return ret;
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
        hide(osd);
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
        osd->backend = &lucidosd_wayland;
        int ret =
            osd->backend->create(&osd->impl, color, font_name, font_size);
        // No usable Wayland display or no layer-shell, so fall back to
        // X11 (XWayland)
        if (ret != LUCIDOSD_BACKEND_UNAVAILABLE || force_wayland) {
            return ret == LUCIDOSD_BACKEND_UNAVAILABLE ? LUCIDOSD_ERROR_SYSTEM
                                                       : ret;
        }
    }
#else
    (void)force_x11;
    if (force_wayland) {
        return LUCIDOSD_ERROR_SYSTEM; // Built without Wayland support
    }
#endif
    osd->backend = &lucidosd_x11;
    return osd->backend->create(&osd->impl, color, font_name, font_size);
}

lucidosd_result_t lucidosd_create(lucidosd_t **result, uint32_t color,
                                  const char *font_name, double font_size)
{
    int ret = lucidosd_check_font(result, font_name, font_size);
    if (result) {
        *result = NULL;
    }
    if (ret) {
        return ret;
    }

    struct lucidosd *osd = calloc(1, sizeof(*osd));
    if (!osd) {
        return LUCIDOSD_ERROR_SYSTEM;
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
        return LUCIDOSD_ERROR_SYSTEM;
    }

    pthread_mutex_lock(&g_lock);
    ret = create_backend(osd, color, font_name, font_size);
    pthread_mutex_unlock(&g_lock);
    if (ret != 0) {
        pthread_cond_destroy(&osd->timer_cond);
        free(osd);
        return ret;
    }
    *result = osd;
    return 0;
}

lucidosd_result_t lucidosd_destroy(lucidosd_t *osd)
{
    if (!osd) {
        return LUCIDOSD_ERROR_NULL_OSD;
    }
    pthread_mutex_lock(&g_lock);
    osd->quit = 1;
    pthread_cond_signal(&osd->timer_cond);
    pthread_mutex_unlock(&g_lock);
    if (osd->timer_started) {
        pthread_join(osd->timer, NULL);
    }

    pthread_mutex_lock(&g_lock);
    osd->backend->destroy(osd->impl);
    pthread_mutex_unlock(&g_lock);

    pthread_cond_destroy(&osd->timer_cond);
    free(osd->text);
    free(osd);
    return 0;
}

// Shows message, and a bar after it unless bar is LUCIDOSD_NO_BAR
static lucidosd_result_t show_new(lucidosd_t *osd, const char *message,
                                  double bar, lucidosd_position_t pos,
                                  int duration_ms)
{
    int nchar, wchar;
    if (!FcUtf8Len((const FcChar8 *)message, (int)strlen(message), &nchar,
                   &wchar)) {
        return LUCIDOSD_ERROR_INVALID_UTF8; // Not valid UTF-8
    }
    char *copy = strdup(message);
    if (!copy) {
        return LUCIDOSD_ERROR_SYSTEM;
    }

    pthread_mutex_lock(&g_lock);
    int ret = show(osd, message, bar, pos);
    if (ret == 0) {
        free(osd->text);
        osd->text = copy;
        copy = NULL;
        osd->bar = bar;
        osd->pos = pos;
        osd->visible = 1;
        if (!set_timeout(osd, duration_ms)) {
            hide(osd);
            ret = LUCIDOSD_ERROR_SYSTEM;
        }
    }
    pthread_mutex_unlock(&g_lock);
    free(copy);
    return ret;
}

lucidosd_result_t lucidosd_text(lucidosd_t *osd, const char *message,
                                lucidosd_position_t pos, int duration_ms)
{
    int ret = lucidosd_check(osd, !message);
    return ret ? ret
               : show_new(osd, message, LUCIDOSD_NO_BAR, pos, duration_ms);
}

lucidosd_result_t lucidosd_bar(lucidosd_t *osd, const char *label,
                               double value, lucidosd_position_t pos,
                               int duration_ms)
{
    return osd ? show_new(osd, label ? label : "", lucidosd_bar_value(value),
                          pos, duration_ms)
               : LUCIDOSD_ERROR_NULL_OSD;
}

lucidosd_result_t lucidosd_set_color(lucidosd_t *osd, uint32_t color)
{
    if (!osd) {
        return LUCIDOSD_ERROR_NULL_OSD;
    }
    pthread_mutex_lock(&g_lock);
    return redraw_and_unlock(osd, osd->backend->set_color(osd->impl, color));
}

lucidosd_result_t lucidosd_set_font(lucidosd_t *osd, const char *font_name,
                                    double font_size)
{
    int ret = lucidosd_check_font(osd, font_name, font_size);
    if (ret) {
        return ret;
    }
    pthread_mutex_lock(&g_lock);
    return redraw_and_unlock(
        osd, osd->backend->set_font(osd->impl, font_name, font_size));
}

lucidosd_result_t lucidosd_set_offset(lucidosd_t *osd, int x, int y)
{
    int ret = lucidosd_check(osd, x < 0 || y < 0);
    if (ret) {
        return ret;
    }
    pthread_mutex_lock(&g_lock);
    osd->offset_x = x;
    osd->offset_y = y;
    return redraw_and_unlock(osd, 0);
}

lucidosd_result_t lucidosd_set_monitor(lucidosd_t *osd, int monitor)
{
    int ret = lucidosd_check(osd, monitor < LUCIDOSD_MONITOR_POINTER);
    if (ret) {
        return ret;
    }
    pthread_mutex_lock(&g_lock);
    osd->monitor = monitor;
    return redraw_and_unlock(osd, 0);
}

int lucidosd_monitor_count(lucidosd_t *osd)
{
    if (!osd) {
        return LUCIDOSD_ERROR_NULL_OSD;
    }
    pthread_mutex_lock(&g_lock);
    int ret = osd->backend->monitor_count(osd->impl);
    pthread_mutex_unlock(&g_lock);
    return ret;
}
