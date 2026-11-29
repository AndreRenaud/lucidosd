// X11 backend for LucidOSD.
//
// The OSD is an override-redirect window (so the window manager neither
// decorates nor focuses it) with an empty input shape, so that clicks pass
// straight through. It is drawn in one of two ways:
//
// - With a compositing manager and a 32-bit ARGB visual, the window is
//   translucent: antialiased text is rendered with per-pixel alpha into a
//   pixmap that becomes the window's background.
// - Otherwise the window's background colour is the text colour, and its
//   bounding shape is set to the outline of the text (X Shape extension).
//   Translucency is then only possible via _NET_WM_WINDOW_OPACITY.
//
// Either way the X server paints the window from its background, so no
// client-side event processing is required to keep it visible. The mode is
// chosen in lucidosd_init().
//
// Threading: all functions may be called from any thread. They are
// serialised with a mutex, and LucidOSD uses its own X connection, so no
// XInitThreads() call is needed.
//
// The public API is in lucidosd_linux.c, which calls into this backend.

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/Xatom.h>
#include <X11/Xft/Xft.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/shape.h>

#include "lucidosd_internal.h"
#include "lucidosd_linux.h"

struct lucidosd_x11 {
    Display *dpy;
    int screen;
    Window win;
    XftFont *font;
    int mapped;
    double scale;  // HiDPI scale factor (Xft.dpi / 96)
    int padding;   // LUCIDOSD_PADDING, scaled
    int margin;    // LUCIDOSD_MARGIN, scaled

    // Translucent (ARGB) mode
    int argb;
    Visual *visual;
    Colormap colormap;
    XftColor text_color;
};

// HiDPI scale factor: the standard Xft.dpi resource relative to 96 DPI,
// which desktops set when scaling is enabled
static double get_scale(Display *dpy)
{
    const char *dpi = XGetDefault(dpy, "Xft", "dpi");
    double value = dpi ? atof(dpi) : 0;
    return value > 0 ? value / 96.0 : 1.0;
}

static struct lucidosd_x11 *g_osd = NULL;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

struct rect {
    int x, y, w, h;
};

// Intersects a with b, returning 0 if they don't overlap
static int intersect(struct rect *a, const struct rect *b)
{
    int x1 = a->x > b->x ? a->x : b->x;
    int y1 = a->y > b->y ? a->y : b->y;
    int x2 = a->x + a->w < b->x + b->w ? a->x + a->w : b->x + b->w;
    int y2 = a->y + a->h < b->y + b->h ? a->y + a->h : b->y + b->h;
    if (x2 <= x1 || y2 <= y1) {
        return 0;
    }
    a->x = x1;
    a->y = y1;
    a->w = x2 - x1;
    a->h = y2 - y1;
    return 1;
}

// Finds the area to place the OSD in: the primary monitor (RandR 1.5),
// minus panels and docks as reported by the window manager's
// _NET_WORKAREA. Falls back to the whole screen.
static struct rect get_work_area(Display *dpy, int screen)
{
    Window root = RootWindow(dpy, screen);
    struct rect area = {0, 0, DisplayWidth(dpy, screen),
                        DisplayHeight(dpy, screen)};

    int event_base, error_base, major = 0, minor = 0;
    if (XRRQueryExtension(dpy, &event_base, &error_base) &&
        XRRQueryVersion(dpy, &major, &minor) &&
        (major > 1 || (major == 1 && minor >= 5))) {
        int count = 0;
        XRRMonitorInfo *monitors = XRRGetMonitors(dpy, root, True, &count);
        if (monitors && count > 0) {
            int chosen = 0;
            for (int i = 0; i < count; i++) {
                if (monitors[i].primary) {
                    chosen = i;
                    break;
                }
            }
            area.x = monitors[chosen].x;
            area.y = monitors[chosen].y;
            area.w = monitors[chosen].width;
            area.h = monitors[chosen].height;
        }
        if (monitors) {
            XRRFreeMonitors(monitors);
        }
    }

    // _NET_WORKAREA holds x, y, width, height for each desktop
    Atom type;
    int format;
    unsigned long count, remaining;
    unsigned char *data = NULL;
    long desktop = 0;
    if (XGetWindowProperty(dpy, root,
                           XInternAtom(dpy, "_NET_CURRENT_DESKTOP", False), 0,
                           1, False, XA_CARDINAL, &type, &format, &count,
                           &remaining, &data) == Success &&
        data && count == 1 && format == 32) {
        desktop = ((long *)data)[0];
    }
    if (data) {
        XFree(data);
        data = NULL;
    }
    if (XGetWindowProperty(dpy, root,
                           XInternAtom(dpy, "_NET_WORKAREA", False), 0, 1024,
                           False, XA_CARDINAL, &type, &format, &count,
                           &remaining, &data) == Success &&
        data && format == 32 && count >= 4) {
        long *values = (long *)data;
        if (desktop < 0 || (unsigned long)(desktop + 1) * 4 > count) {
            desktop = 0;
        }
        struct rect work = {(int)values[desktop * 4],
                            (int)values[desktop * 4 + 1],
                            (int)values[desktop * 4 + 2],
                            (int)values[desktop * 4 + 3]};
        struct rect clipped = area;
        if (intersect(&clipped, &work)) {
            area = clipped;
        }
    }
    if (data) {
        XFree(data);
    }
    return area;
}

static void set_atom_property(Display *dpy, Window win, const char *name,
                              const char *value)
{
    Atom prop = XInternAtom(dpy, name, False);
    Atom val = XInternAtom(dpy, value, False);
    XChangeProperty(dpy, win, prop, XA_ATOM, 32, PropModeReplace,
                    (unsigned char *)&val, 1);
}

// Returns non-zero (and the visual) if a compositing manager is running
// and there is a 32-bit visual with an alpha channel to draw translucently
static int find_argb_visual(Display *dpy, int screen, Visual **visual)
{
    char name[32];
    snprintf(name, sizeof(name), "_NET_WM_CM_S%d", screen);
    if (XGetSelectionOwner(dpy, XInternAtom(dpy, name, False)) == None) {
        return 0; // No compositing manager
    }
    XVisualInfo info;
    if (!XMatchVisualInfo(dpy, screen, 32, TrueColor, &info)) {
        return 0;
    }
    XRenderPictFormat *format = XRenderFindVisualFormat(dpy, info.visual);
    if (!format || format->type != PictTypeDirect ||
        !format->direct.alphaMask) {
        return 0;
    }
    *visual = info.visual;
    return 1;
}

static XftFont *open_font(Display *dpy, int screen, const char *font_name,
                          double font_size, int antialias)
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
    // font (to match the Cocoa backend). Without translucency antialiasing
    // is disabled, since the glyphs only build a 1-bit shape mask.
    return XftFontOpen(dpy, screen, XFT_FAMILY, XftTypeString, font_name,
                       XFT_FAMILY, XftTypeString, "monospace",
                       XFT_PIXEL_SIZE, XftTypeDouble, font_size,
                       XFT_ANTIALIAS, XftTypeBool, antialias ? True : False,
                       NULL);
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
        if (osd->argb && osd->colormap) {
            XftColorFree(osd->dpy, osd->visual, osd->colormap,
                         &osd->text_color);
            XFreeColormap(osd->dpy, osd->colormap);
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

    Window root = RootWindow(osd->dpy, osd->screen);
    osd->argb = find_argb_visual(osd->dpy, osd->screen, &osd->visual);

    // font_size is in logical pixels; scale it for HiDPI screens
    osd->scale = get_scale(osd->dpy);
    osd->padding = (int)(LUCIDOSD_PADDING * osd->scale + 0.5);
    osd->margin = (int)(LUCIDOSD_MARGIN * osd->scale + 0.5);
    osd->font = open_font(osd->dpy, osd->screen, font_name,
                          font_size * osd->scale, osd->argb);
    if (!osd->font) {
        free_osd(osd);
        return -4;
    }

    unsigned int red = (color >> 24) & 0xFF;
    unsigned int green = (color >> 16) & 0xFF;
    unsigned int blue = (color >> 8) & 0xFF;
    unsigned int alpha = color & 0xFF;

    XSetWindowAttributes attrs;
    memset(&attrs, 0, sizeof(attrs));
    attrs.override_redirect = True;
    attrs.border_pixel = 0;
    attrs.event_mask = 0;
    unsigned long mask =
        CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask;

    if (osd->argb) {
        // Translucent: transparent background, text drawn with alpha
        osd->colormap =
            XCreateColormap(osd->dpy, root, osd->visual, AllocNone);
        attrs.colormap = osd->colormap;
        attrs.background_pixel = 0;
        mask |= CWColormap;

        // XRender colours are premultiplied
        XRenderColor rc;
        rc.red = (unsigned short)(red * alpha * 257 / 255);
        rc.green = (unsigned short)(green * alpha * 257 / 255);
        rc.blue = (unsigned short)(blue * alpha * 257 / 255);
        rc.alpha = (unsigned short)(alpha * 257);
        if (!XftColorAllocValue(osd->dpy, osd->visual, osd->colormap, &rc,
                                &osd->text_color)) {
            free_osd(osd);
            return -4;
        }
        osd->win = XCreateWindow(osd->dpy, root, 0, 0, 1, 1, 0, 32,
                                 InputOutput, osd->visual, mask, &attrs);
    } else {
        // Shaped: the background colour is the text colour
        XColor xc;
        xc.red = red * 257;
        xc.green = green * 257;
        xc.blue = blue * 257;
        xc.flags = DoRed | DoGreen | DoBlue;
        Colormap cmap = DefaultColormap(osd->dpy, osd->screen);
        if (!XAllocColor(osd->dpy, cmap, &xc)) {
            xc.pixel = WhitePixel(osd->dpy, osd->screen);
        }
        attrs.background_pixel = xc.pixel;
        osd->win =
            XCreateWindow(osd->dpy, root, 0, 0, 1, 1, 0, CopyFromParent,
                          InputOutput, CopyFromParent, mask, &attrs);
    }
    if (!osd->win) {
        free_osd(osd);
        return -4;
    }

    XStoreName(osd->dpy, osd->win, "LucidOSD");
    XClassHint class_hint = {"lucidosd", "LucidOSD"};
    XSetClassHint(osd->dpy, osd->win, &class_hint);
    set_atom_property(osd->dpy, osd->win, "_NET_WM_WINDOW_TYPE",
                      "_NET_WM_WINDOW_TYPE_NOTIFICATION");

    if (!osd->argb) {
        // Opacity for the shaped window: honoured by compositing managers,
        // ignored otherwise. (Translucent windows carry alpha per pixel.)
        unsigned long opacity = alpha * 0x01010101UL;
        XChangeProperty(osd->dpy, osd->win,
                        XInternAtom(osd->dpy, "_NET_WM_WINDOW_OPACITY", False),
                        XA_CARDINAL, 32, PropModeReplace,
                        (unsigned char *)&opacity, 1);
    }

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

// Draws each line of message, starting at (x, top)
static void draw_lines(XftDraw *draw, XftColor *color, XftFont *font, int x,
                       int top, const char *message)
{
    int line_height = font->ascent + font->descent;
    int y = top + font->ascent;
    const char *line = message;
    for (;;) {
        const char *nl = strchr(line, '\n');
        int len = nl ? (int)(nl - line) : (int)strlen(line);
        XftDrawStringUtf8(draw, color, font, x, y, (const FcChar8 *)line,
                          len);
        if (!nl) {
            break;
        }
        line = nl + 1;
        y += line_height;
    }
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

    int pad = g_osd->padding;
    int win_w = text_w + pad * 2;
    int win_h = lines * line_height + pad * 2;

    if (g_osd->argb) {
        // Render antialiased text with alpha into a transparent pixmap and
        // make it the window background
        Pixmap pixmap = XCreatePixmap(dpy, g_osd->win, win_w, win_h, 32);
        XftDraw *draw =
            XftDrawCreate(dpy, pixmap, g_osd->visual, g_osd->colormap);
        if (draw) {
            XRenderColor clear = {0, 0, 0, 0};
            XRenderFillRectangle(dpy, PictOpSrc, XftDrawPicture(draw),
                                 &clear, 0, 0, win_w, win_h);
            draw_lines(draw, &g_osd->text_color, font, pad, pad, message);
            XftDrawDestroy(draw);
        }
        XSetWindowBackgroundPixmap(dpy, g_osd->win, pixmap);
        XFreePixmap(dpy, pixmap);
    } else {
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
            draw_lines(draw, &on, font, pad, pad, message);
            XftDrawDestroy(draw);
        }

        XShapeCombineMask(dpy, g_osd->win, ShapeBounding, 0, 0, mask,
                          ShapeSet);
        XFreePixmap(dpy, mask);
    }

    // Position the window within the primary monitor's work area
    struct rect area = get_work_area(dpy, g_osd->screen);
    int x, y;
    lucidosd_place(pos, area.x, area.y, area.w, area.h, win_w, win_h,
                   g_osd->margin, &x, &y);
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

int lucidosd_x11_init(uint32_t color, const char *font_name,
                      double font_size)
{
    pthread_mutex_lock(&g_lock);
    int ret = init_locked(color, font_name, font_size);
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_x11_text(const char *message, lucidosd_position_t pos)
{
    pthread_mutex_lock(&g_lock);
    int ret = text_locked(message, pos);
    pthread_mutex_unlock(&g_lock);
    return ret;
}

int lucidosd_x11_cleanup(void)
{
    pthread_mutex_lock(&g_lock);
    int ret = cleanup_locked();
    pthread_mutex_unlock(&g_lock);
    return ret;
}
