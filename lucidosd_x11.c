// X11 backend for LucidOSD.
//
// The OSD is an override-redirect window (so the window manager neither
// decorates nor focuses it) whose background colour is the text colour. The
// window's bounding shape is set to the outline of the rendered text using
// the X Shape extension, and its input shape is emptied so that clicks pass
// straight through. Because the X server paints the window background
// itself, no client-side event processing is required to keep it visible.
//
// Translucency is requested via _NET_WM_WINDOW_OPACITY, which only takes
// effect when a compositing manager is running.
//
// Threading: all functions may be called from any thread. They are
// serialised with a mutex, and LucidOSD uses its own X connection, so no
// XInitThreads() call is needed.

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>

#include "lucidosd_internal.h"

struct lucidosd_x11 {
    Display *dpy;
    int screen;
    Window win;
    XftFont *font;
    int mapped;
};

static struct lucidosd_x11 *g_osd = NULL;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static void set_atom_property(Display *dpy, Window win, const char *name,
                              const char *value)
{
    Atom prop = XInternAtom(dpy, name, False);
    Atom val = XInternAtom(dpy, value, False);
    XChangeProperty(dpy, win, prop, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&val, 1);
}

static XftFont *open_font(Display *dpy, int screen, const char *font_name,
                          double font_size)
{
    // Make Xft free fonts as soon as they are closed, rather than caching
    // them until XCloseDisplay. Otherwise Xft frees the cached glyphs from
    // its close-display hook, after XRender's hook has already run, which
    // leaves a stale XRender entry for this Display. A later XOpenDisplay
    // that reuses the same address (e.g. lucidosd_init after
    // lucidosd_cleanup) then sends requests with garbage opcodes. This is
    // our private connection, so changing its defaults is safe.
    FcPattern *defaults = FcPatternCreate();
    if (defaults) {
        FcPatternAddInteger(defaults, XFT_MAX_UNREF_FONTS, 0);
        XftDefaultSet(dpy, defaults); // Takes ownership
    }

    // Ask for the requested family first, falling back to any monospace
    // font (to match the Cocoa backend). Antialiasing is disabled since the
    // glyphs are only used to build a 1-bit shape mask.
    return XftFontOpen(dpy, screen, XFT_FAMILY, XftTypeString, font_name,
                       XFT_FAMILY, XftTypeString, "monospace",
                       XFT_PIXEL_SIZE, XftTypeDouble, font_size,
                       XFT_ANTIALIAS, XftTypeBool, False, NULL);
}

static void free_osd(struct lucidosd_x11 *osd)
{
    if (!osd) {
        return;
    }
    if (osd->dpy) {
        if (osd->font) {
            XftFontClose(osd->dpy, osd->font);
        }
        if (osd->win) {
            XDestroyWindow(osd->dpy, osd->win);
        }
        XCloseDisplay(osd->dpy);
    }
    free(osd);
}

static int init_locked(uint32_t color, const char *font_name,
                       double font_size)
{
    if (g_osd) {
        return -1; // Already initialized
    }
    if (!font_name) {
        return -2; // Invalid font name
    }
    if (font_size <= 0) {
        return -3; // Invalid font size
    }

    struct lucidosd_x11 *osd = calloc(1, sizeof(*osd));
    if (!osd) {
        return -4;
    }

    osd->dpy = XOpenDisplay(NULL);
    if (!osd->dpy) {
        free_osd(osd);
        return -4; // No X display
    }
    osd->screen = DefaultScreen(osd->dpy);

    int shape_event, shape_error, shape_major, shape_minor;
    if (!XShapeQueryExtension(osd->dpy, &shape_event, &shape_error) ||
        !XShapeQueryVersion(osd->dpy, &shape_major, &shape_minor)) {
        free_osd(osd);
        return -4; // Shape extension is required
    }

    osd->font = open_font(osd->dpy, osd->screen, font_name, font_size);
    if (!osd->font) {
        free_osd(osd);
        return -4;
    }

    // Convert the RGBA colour into a pixel value for the default visual
    XColor xc;
    xc.red = ((color >> 24) & 0xFF) * 257;
    xc.green = ((color >> 16) & 0xFF) * 257;
    xc.blue = ((color >> 8) & 0xFF) * 257;
    xc.flags = DoRed | DoGreen | DoBlue;
    Colormap cmap = DefaultColormap(osd->dpy, osd->screen);
    if (!XAllocColor(osd->dpy, cmap, &xc)) {
        xc.pixel = WhitePixel(osd->dpy, osd->screen);
    }

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.override_redirect = True;
    attrs.background_pixel = xc.pixel;
    attrs.border_pixel = 0;
    attrs.event_mask = 0;

    osd->win = XCreateWindow(
        osd->dpy, RootWindow(osd->dpy, osd->screen), 0, 0, 1, 1, 0,
        CopyFromParent, InputOutput, CopyFromParent,
        CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask,
        &attrs);
    if (!osd->win) {
        free_osd(osd);
        return -4;
    }

    XStoreName(osd->dpy, osd->win, "LucidOSD");
    XClassHint class_hint = {"lucidosd", "LucidOSD"};
    XSetClassHint(osd->dpy, osd->win, &class_hint);
    set_atom_property(osd->dpy, osd->win, "_NET_WM_WINDOW_TYPE",
                      "_NET_WM_WINDOW_TYPE_NOTIFICATION");

    // Opacity is honoured by compositing managers (ignored otherwise)
    unsigned long opacity = (color & 0xFF) * 0x01010101UL;
    XChangeProperty(osd->dpy, osd->win,
                    XInternAtom(osd->dpy, "_NET_WM_WINDOW_OPACITY", False),
                    XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)&opacity, 1);

    // Make the window click-through by giving it an empty input shape
    // (requires Shape 1.1 or later)
    if (shape_major > 1 || (shape_major == 1 && shape_minor >= 1)) {
        XShapeCombineRectangles(osd->dpy, osd->win, ShapeInput, 0, 0, NULL,
                                0, ShapeSet, YXBanded);
    }

    XSync(osd->dpy, False);
    g_osd = osd;
    return 0;
}

static int text_locked(const char *message, lucidosd_position_t pos)
{
    if (!g_osd) {
        return -1; // Not initialized
    }
    if (!message) {
        return -2; // Invalid message
    }

    int msg_len = (int)strlen(message);
    int nchar, wchar;
    if (!FcUtf8Len((const FcChar8 *)message, msg_len, &nchar, &wchar)) {
        return -3; // Not valid UTF-8
    }

    Display *dpy = g_osd->dpy;
    XftFont *font = g_osd->font;
    int line_height = font->ascent + font->descent;

    // Measure each line of the message
    int text_w = 0;
    int lines = 0;
    const char *line = message;
    for (;;) {
        const char *nl = strchr(line, '\n');
        int len = nl ? (int)(nl - line) : (int)strlen(line);
        XGlyphInfo extents;
        XftTextExtentsUtf8(dpy, font, (const FcChar8 *)line, len, &extents);
        if (extents.xOff > text_w) {
            text_w = extents.xOff;
        }
        lines++;
        if (!nl) {
            break;
        }
        line = nl + 1;
    }

    int win_w = text_w + LUCIDOSD_PADDING * 2;
    int win_h = lines * line_height + LUCIDOSD_PADDING * 2;

    // Render the text into a 1-bit mask and use it as the window shape
    Pixmap mask = XCreatePixmap(dpy, g_osd->win, win_w, win_h, 1);
    GC gc = XCreateGC(dpy, mask, 0, NULL);
    XSetForeground(dpy, gc, 0);
    XFillRectangle(dpy, mask, gc, 0, 0, win_w, win_h);
    XFreeGC(dpy, gc);

    XftDraw *draw = XftDrawCreateBitmap(dpy, mask);
    if (draw) {
        XftColor on;
        memset(&on, 0, sizeof(on));
        on.pixel = 1;
        on.color.red = on.color.green = on.color.blue = 0xFFFF;
        on.color.alpha = 0xFFFF;

        int y = LUCIDOSD_PADDING + font->ascent;
        line = message;
        for (;;) {
            const char *nl = strchr(line, '\n');
            int len = nl ? (int)(nl - line) : (int)strlen(line);
            XftDrawStringUtf8(draw, &on, font, LUCIDOSD_PADDING, y,
                              (const FcChar8 *)line, len);
            if (!nl) {
                break;
            }
            line = nl + 1;
            y += line_height;
        }
        XftDrawDestroy(draw);
    }

    XShapeCombineMask(dpy, g_osd->win, ShapeBounding, 0, 0, mask, ShapeSet);
    XFreePixmap(dpy, mask);

    // Position the window within the screen
    // TODO: honour _NET_WORKAREA and multiple monitors
    int x, y;
    lucidosd_place(pos, 0, 0, DisplayWidth(dpy, g_osd->screen),
                   DisplayHeight(dpy, g_osd->screen), win_w, win_h, &x, &y);
    XMoveResizeWindow(dpy, g_osd->win, x, y, win_w, win_h);

    if (!g_osd->mapped) {
        XMapRaised(dpy, g_osd->win);
        g_osd->mapped = 1;
    } else {
        XRaiseWindow(dpy, g_osd->win);
    }
    XClearWindow(dpy, g_osd->win);
    XSync(dpy, False);

    return 0;
}

static int cleanup_locked(void)
{
    if (!g_osd) {
        return -1; // Not initialized
    }
    free_osd(g_osd);
    g_osd = NULL;
    return 0;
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

    pthread_mutex_lock(&g_lock);
    int ret = text_locked(message, pos);
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_cleanup(void)
{
    pthread_mutex_lock(&g_lock);
    int ret = cleanup_locked();
    pthread_mutex_unlock(&g_lock);
    return ret;
}
