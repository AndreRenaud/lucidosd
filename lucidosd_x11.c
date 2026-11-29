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
// chosen in create().
//
// Threading: each OSD has its own X connection, and lucidosd_linux.c never
// calls into this backend from two threads at once, so no XInitThreads()
// call is needed.
//
// The public API is in lucidosd_linux.c, which calls into this backend.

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

#ifndef FC_COLOR // fontconfig before 2.13.91, which ignores it
#define FC_COLOR "color"
#endif
#include "lucidosd_linux.h"

struct lucidosd_impl {
    Display *dpy;
    int screen;
    Window win;
    XftFont *font;
    XftFont *fallbacks[8]; // For characters that font doesn't have
    int fallback_count;
    double pixel_size;
    int mapped;
    double scale; // HiDPI scale factor (Xft.dpi / 96)
    int padding;  // LUCIDOSD_PADDING, scaled

    // Translucent (ARGB) mode
    int argb;
    Visual *visual;
    Colormap colormap;
    XftColor text_color;
    int text_color_set;
};

// HiDPI scale factor: the standard Xft.dpi resource relative to 96 DPI,
// which desktops set when scaling is enabled
static double get_scale(Display *dpy)
{
    const char *dpi = XGetDefault(dpy, "Xft", "dpi");
    double value = dpi ? atof(dpi) : 0;
    return value > 0 ? value / 96.0 : 1.0;
}

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

// Reads a CARDINAL[] property of the root window. Returns the number of
// values (0 if it isn't set); free *values with XFree.
static unsigned long get_cardinals(Display *dpy, Window root,
                                   const char *name, long **values)
{
    Atom type;
    int format;
    unsigned long count = 0, remaining;
    unsigned char *data = NULL;
    if (XGetWindowProperty(dpy, root, XInternAtom(dpy, name, False), 0, 1024,
                           False, XA_CARDINAL, &type, &format, &count,
                           &remaining, &data) != Success ||
        format != 32) {
        count = 0;
    }
    *values = (long *)data;
    return data ? count : 0;
}

// Gets the bounds of the monitors (RandR 1.5) and the array index of the
// primary one. Without RandR 1.5 the whole screen is one monitor. Returns
// the number of monitors.
static int get_monitors(Display *dpy, int screen,
                        struct lucidosd_rect monitors[LUCIDOSD_MAX_MONITORS],
                        int *primary)
{
    Window root = RootWindow(dpy, screen);
    int count = 0;
    *primary = 0;

    int event_base, error_base, major = 0, minor = 0;
    if (XRRQueryExtension(dpy, &event_base, &error_base) &&
        XRRQueryVersion(dpy, &major, &minor) &&
        (major > 1 || (major == 1 && minor >= 5))) {
        int found = 0;
        XRRMonitorInfo *info = XRRGetMonitors(dpy, root, True, &found);
        for (int i = 0; info && i < found && count < LUCIDOSD_MAX_MONITORS;
             i++) {
            if (info[i].primary) {
                *primary = count;
            }
            monitors[count++] = (struct lucidosd_rect){
                info[i].x, info[i].y, info[i].width, info[i].height};
        }
        if (info) {
            XRRFreeMonitors(info);
        }
    }
    if (count == 0) {
        monitors[0] = (struct lucidosd_rect){0, 0, DisplayWidth(dpy, screen),
                                             DisplayHeight(dpy, screen)};
        count = 1;
    }
    return count;
}

// Finds the area to place the OSD in: the chosen monitor (see
// lucidosd_set_monitor), minus panels and docks as reported by the window
// manager's _NET_WORKAREA.
static struct lucidosd_rect get_work_area(Display *dpy, int screen,
                                          int monitor)
{
    Window root = RootWindow(dpy, screen);
    struct lucidosd_rect monitors[LUCIDOSD_MAX_MONITORS];
    int primary;
    int monitor_count = get_monitors(dpy, screen, monitors, &primary);

    int pointer[2], *have_pointer = NULL;
    if (monitor == LUCIDOSD_MONITOR_POINTER) {
        Window root_ret, child;
        int win_x, win_y;
        unsigned int mask;
        if (XQueryPointer(dpy, root, &root_ret, &child, &pointer[0],
                          &pointer[1], &win_x, &win_y, &mask)) {
            have_pointer = pointer;
        }
    }
    struct lucidosd_rect area = monitors[lucidosd_choose_monitor(
        monitors, monitor_count, monitor, primary, have_pointer)];

    // _NET_WORKAREA holds x, y, width, height for each desktop
    long *values;
    long desktop = 0;
    if (get_cardinals(dpy, root, "_NET_CURRENT_DESKTOP", &values) == 1) {
        desktop = values[0];
    }
    if (values) {
        XFree(values);
    }
    unsigned long count = get_cardinals(dpy, root, "_NET_WORKAREA", &values);
    if (count >= 4) {
        if (desktop < 0 || (unsigned long)(desktop + 1) * 4 > count) {
            desktop = 0;
        }
        const long *w = &values[desktop * 4];
        int x1 = MAX(area.x, (int)w[0]), y1 = MAX(area.y, (int)w[1]);
        int x2 = MIN(area.x + area.w, (int)(w[0] + w[2]));
        int y2 = MIN(area.y + area.h, (int)(w[1] + w[3]));
        if (x2 > x1 && y2 > y1) {
            area = (struct lucidosd_rect){x1, y1, x2 - x1, y2 - y1};
        }
    }
    if (values) {
        XFree(values);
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
    // that reuses the same address (e.g. lucidosd_create after
    // lucidosd_destroy) then sends requests with garbage opcodes. This is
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
                       XFT_FAMILY, XftTypeString, "monospace", XFT_PIXEL_SIZE,
                       XftTypeDouble, font_size, XFT_ANTIALIAS, XftTypeBool,
                       antialias ? True : False, NULL);
}

static void close_fallbacks(struct lucidosd_impl *osd)
{
    while (osd->fallback_count > 0) {
        XftFontClose(osd->dpy, osd->fallbacks[--osd->fallback_count]);
    }
}

static void destroy(struct lucidosd_impl *osd)
{
    if (osd->dpy) {
        close_fallbacks(osd);
        if (osd->font) {
            XftFontClose(osd->dpy, osd->font);
        }
        if (osd->win) {
            XDestroyWindow(osd->dpy, osd->win);
        }
        if (osd->text_color_set) {
            XftColorFree(osd->dpy, osd->visual, osd->colormap,
                         &osd->text_color);
        }
        if (osd->argb && osd->colormap) {
            XFreeColormap(osd->dpy, osd->colormap);
        }
        XCloseDisplay(osd->dpy);
    }
    free(osd);
}

// Sets the colour of the text. In translucent mode this is the colour the
// glyphs are drawn in; in shaped mode it is the window's background (the
// glyphs only form its shape), with the alpha as the window opacity.
static int set_color(struct lucidosd_impl *osd, uint32_t color)
{
    unsigned int red = (color >> 24) & 0xFF;
    unsigned int green = (color >> 16) & 0xFF;
    unsigned int blue = (color >> 8) & 0xFF;
    unsigned int alpha = color & 0xFF;

    if (osd->argb) {
        // XRender colours are premultiplied
        XRenderColor rc;
        rc.red = (unsigned short)(red * alpha * 257 / 255);
        rc.green = (unsigned short)(green * alpha * 257 / 255);
        rc.blue = (unsigned short)(blue * alpha * 257 / 255);
        rc.alpha = (unsigned short)(alpha * 257);
        XftColor text_color;
        if (!XftColorAllocValue(osd->dpy, osd->visual, osd->colormap, &rc,
                                &text_color)) {
            return LUCIDOSD_ERROR_SYSTEM;
        }
        if (osd->text_color_set) {
            XftColorFree(osd->dpy, osd->visual, osd->colormap,
                         &osd->text_color);
        }
        osd->text_color = text_color;
        osd->text_color_set = 1;
        return 0;
    }

    XColor xc;
    xc.red = red * 257;
    xc.green = green * 257;
    xc.blue = blue * 257;
    xc.flags = DoRed | DoGreen | DoBlue;
    Colormap cmap = DefaultColormap(osd->dpy, osd->screen);
    if (!XAllocColor(osd->dpy, cmap, &xc)) {
        xc.pixel = WhitePixel(osd->dpy, osd->screen);
    }
    XSetWindowBackground(osd->dpy, osd->win, xc.pixel);

    // Opacity for the shaped window: honoured by compositing managers,
    // ignored otherwise. (Translucent windows carry alpha per pixel.)
    unsigned long opacity = alpha * 0x01010101UL;
    XChangeProperty(osd->dpy, osd->win,
                    XInternAtom(osd->dpy, "_NET_WM_WINDOW_OPACITY", False),
                    XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *)&opacity, 1);
    return 0;
}

static int set_font(struct lucidosd_impl *osd, const char *font_name,
                    double font_size)
{
    // font_size is in logical pixels; scale it for HiDPI screens
    XftFont *font = open_font(osd->dpy, osd->screen, font_name,
                              font_size * osd->scale, osd->argb);
    if (!font) {
        return LUCIDOSD_ERROR_SYSTEM;
    }
    if (osd->font) {
        XftFontClose(osd->dpy, osd->font);
    }
    close_fallbacks(osd); // Sized for the old font
    osd->font = font;
    osd->pixel_size = font_size * osd->scale;
    return 0;
}

// Opens a font of the OSD's size that has ch: monochrome if possible (so
// that it is drawn in the text colour), or else in colour (emoji)
static XftFont *open_fallback(struct lucidosd_impl *osd, FcChar32 ch)
{
    XftFont *font = NULL;
    FcCharSet *set = FcCharSetCreate();
    FcCharSetAddChar(set, ch);
    for (int color = 0; color < 2 && !font; color++) {
        font = XftFontOpen(osd->dpy, osd->screen, FC_CHARSET, FcTypeCharSet,
                           set, FC_COLOR, FcTypeBool, color, XFT_PIXEL_SIZE,
                           XftTypeDouble, osd->pixel_size, XFT_ANTIALIAS,
                           XftTypeBool, osd->argb ? True : False, NULL);
        if (font && !XftCharExists(osd->dpy, font, ch)) {
            XftFontClose(osd->dpy, font);
            font = NULL;
        }
    }
    FcCharSetDestroy(set);
    return font;
}

// The font to draw ch with: the OSD's font, or a fallback font that has ch,
// or (if no font has it) the OSD's font, which draws a box
static XftFont *font_for(struct lucidosd_impl *osd, FcChar32 ch)
{
    if (XftCharExists(osd->dpy, osd->font, ch)) {
        return osd->font;
    }
    for (int i = 0; i < osd->fallback_count; i++) {
        if (XftCharExists(osd->dpy, osd->fallbacks[i], ch)) {
            return osd->fallbacks[i];
        }
    }
    XftFont *font = osd->fallback_count < 8 ? open_fallback(osd, ch) : NULL;
    if (!font) {
        return osd->font;
    }
    osd->fallbacks[osd->fallback_count++] = font;
    return font;
}

static int create(struct lucidosd_impl **result, uint32_t color,
                  const char *font_name, double font_size)
{
    struct lucidosd_impl *osd = calloc(1, sizeof(*osd));
    if (!osd) {
        return LUCIDOSD_ERROR_SYSTEM;
    }

    osd->dpy = XOpenDisplay(NULL);
    if (!osd->dpy) {
        destroy(osd);
        return LUCIDOSD_ERROR_SYSTEM; // No X display
    }
    osd->screen = DefaultScreen(osd->dpy);

    int shape_event, shape_error, shape_major, shape_minor;
    if (!XShapeQueryExtension(osd->dpy, &shape_event, &shape_error) ||
        !XShapeQueryVersion(osd->dpy, &shape_major, &shape_minor)) {
        destroy(osd);
        return LUCIDOSD_ERROR_SYSTEM; // Shape extension is required
    }

    Window root = RootWindow(osd->dpy, osd->screen);
    osd->argb = find_argb_visual(osd->dpy, osd->screen, &osd->visual);

    osd->scale = get_scale(osd->dpy);
    osd->padding = (int)(LUCIDOSD_PADDING * osd->scale + 0.5);
    if (set_font(osd, font_name, font_size) != 0) {
        destroy(osd);
        return LUCIDOSD_ERROR_SYSTEM;
    }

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
        osd->win = XCreateWindow(osd->dpy, root, 0, 0, 1, 1, 0, 32,
                                 InputOutput, osd->visual, mask, &attrs);
    } else {
        // Shaped: the background colour (set by set_color) is the text
        // colour
        attrs.background_pixel = WhitePixel(osd->dpy, osd->screen);
        osd->win =
            XCreateWindow(osd->dpy, root, 0, 0, 1, 1, 0, CopyFromParent,
                          InputOutput, CopyFromParent, mask, &attrs);
    }
    if (!osd->win || set_color(osd, color) != 0) {
        destroy(osd);
        return LUCIDOSD_ERROR_SYSTEM;
    }

    XStoreName(osd->dpy, osd->win, "LucidOSD");
    XClassHint class_hint = {"lucidosd", "LucidOSD"};
    XSetClassHint(osd->dpy, osd->win, &class_hint);
    set_atom_property(osd->dpy, osd->win, "_NET_WM_WINDOW_TYPE",
                      "_NET_WM_WINDOW_TYPE_NOTIFICATION");

    // Make the window click-through by giving it an empty input shape
    // (requires Shape 1.1 or later)
    if (shape_major > 1 || (shape_major == 1 && shape_minor >= 1)) {
        XShapeCombineRectangles(osd->dpy, osd->win, ShapeInput, 0, 0, NULL, 0,
                                ShapeSet, YXBanded);
    }

    XSync(osd->dpy, False);
    *result = osd;
    return 0;
}

// Measures the lines of message, and draws them (if draw is set) with
// their top-left corner at (pad, pad). Returns the width; sets *height.
static int draw_lines(struct lucidosd_impl *osd, XftDraw *draw,
                      XftColor *color, const char *message, int *height)
{
    XftFont *font = osd->font;
    int width = 0, y = osd->padding + font->ascent;
    for (const char *line = message, *next; line; line = next) {
        int len = lucidosd_line(line, &next), x = osd->padding;
        FcChar32 ch;
        for (int used; len > 0; line += used, len -= used) {
            used = FcUtf8ToUcs4((const FcChar8 *)line, &ch, len);
            if (used <= 0) {
                break;
            }
            XftFont *glyph_font = font_for(osd, ch);
            FT_UInt glyph = XftCharIndex(osd->dpy, glyph_font, ch);
            XGlyphInfo extents;
            XftGlyphExtents(osd->dpy, glyph_font, &glyph, 1, &extents);
            if (draw) {
                XftDrawGlyphs(draw, color, glyph_font, x, y, &glyph, 1);
            }
            x += extents.xOff;
        }
        width = MAX(width, x - osd->padding);
        y += font->ascent + font->descent;
    }
    *height = y - font->ascent - osd->padding;
    return width;
}

static int show(struct lucidosd_impl *osd, const char *message, double bar,
                lucidosd_position_t pos, int offset_x, int offset_y,
                int monitor)
{
    Display *dpy = osd->dpy;
    int pad = osd->padding;
    int text_h, text_w = draw_lines(osd, NULL, NULL, message, &text_h);
    struct lucidosd_rect bar_rect;
    if (bar >= 0) {
        text_w = lucidosd_bar_place(text_w, text_h,
                                    osd->font->ascent + osd->font->descent,
                                    pad, &bar_rect);
    }
    int win_w = text_w + pad * 2;
    int win_h = text_h + pad * 2;

    // Translucent: antialiased text with alpha in a 32-bit pixmap, which
    // becomes the window background. Shaped: the text in a 1-bit mask,
    // which becomes the window shape.
    Pixmap pixmap =
        XCreatePixmap(dpy, osd->win, win_w, win_h, osd->argb ? 32 : 1);
    XftDraw *draw =
        osd->argb ? XftDrawCreate(dpy, pixmap, osd->visual, osd->colormap)
                  : XftDrawCreateBitmap(dpy, pixmap);
    XftColor on = {1, {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF}}, off = {0, {0}};
    XftColor *color = osd->argb ? &osd->text_color : &on;
    if (draw) {
        XftDrawRect(draw, &off, 0, 0, win_w, win_h);
        draw_lines(osd, draw, color, message, &text_h);
        struct lucidosd_rect rects[5];
        int count = bar >= 0 ? lucidosd_bar_rects(bar, bar_rect, rects) : 0;
        for (int i = 0; i < count; i++) {
            XftDrawRect(draw, color, rects[i].x, rects[i].y, rects[i].w,
                        rects[i].h);
        }
        XftDrawDestroy(draw);
    }
    if (osd->argb) {
        XSetWindowBackgroundPixmap(dpy, osd->win, pixmap);
    } else {
        XShapeCombineMask(dpy, osd->win, ShapeBounding, 0, 0, pixmap,
                          ShapeSet);
    }
    XFreePixmap(dpy, pixmap);

    // Position the window within the chosen monitor's work area
    struct lucidosd_rect area = get_work_area(dpy, osd->screen, monitor);
    int x, y;
    lucidosd_place(pos, area, win_w, win_h,
                   (int)(offset_x * osd->scale + 0.5),
                   (int)(offset_y * osd->scale + 0.5), &x, &y);
    XMoveResizeWindow(dpy, osd->win, x, y, win_w, win_h);

    if (!osd->mapped) {
        XMapRaised(dpy, osd->win);
        osd->mapped = 1;
    } else {
        XRaiseWindow(dpy, osd->win);
    }
    XClearWindow(dpy, osd->win);
    XSync(dpy, False);

    return 0;
}

static void hide(struct lucidosd_impl *osd)
{
    XUnmapWindow(osd->dpy, osd->win);
    osd->mapped = 0;
    XSync(osd->dpy, False);
}

static int monitor_count(struct lucidosd_impl *osd)
{
    struct lucidosd_rect monitors[LUCIDOSD_MAX_MONITORS];
    int primary;
    return get_monitors(osd->dpy, osd->screen, monitors, &primary);
}

const struct lucidosd_backend lucidosd_x11 = {
    create, show, hide, set_color, set_font, monitor_count, destroy,
};
