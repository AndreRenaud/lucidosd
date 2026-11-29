// Wayland backend for LucidOSD.
//
// The OSD is a wlr-layer-shell surface on the overlay layer. It is anchored
// to the edges for the requested position, the OSD's offsets in from them,
// so the compositor also keeps it clear of panels. It has an empty input
// region (clicks pass through) and never takes keyboard focus.
//
// Text is rasterised with FreeType (the font is found with fontconfig) into
// a shared-memory ARGB buffer, so it is antialiased and translucent. Buffers
// are rendered at the largest output scale so text is sharp on HiDPI
// screens.
//
// lucidosd_set_monitor() picks a wl_output by its position (from
// xdg-output, as wlroots always gives 0,0 in wl_output). There is no
// primary output and no global pointer position, so for
// LUCIDOSD_MONITOR_PRIMARY and LUCIDOSD_MONITOR_POINTER the compositor
// chooses the output.
//
// Each OSD has its own Wayland connection. Wayland events are handled
// during each call, so nothing needs servicing in between. lucidosd_linux.c
// never calls into this backend from two threads at once.
//
// The public API is in lucidosd_linux.c, which calls into this backend.

#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <wayland-client.h>

#include "lucidosd_internal.h"
#include "lucidosd_linux.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#include "xdg-output-unstable-v1-client-protocol.h"

struct buffer {
    struct wl_buffer *wl;
    void *data;
    size_t size;
    int busy; // Attached and not yet released by the compositor
    struct buffer *next;
};

struct output {
    struct wl_output *wl;
    struct zxdg_output_v1 *xdg;
    uint32_t name;
    int x, y; // Position in the compositor's global space
    int scale;
    struct output *next;
};

struct lucidosd_wayland {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct zxdg_output_manager_v1 *output_manager; // NULL if not supported
    struct output *outputs;

    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    uint32_t surface_output; // Registry name of its output, 0 for any
    int configured;
    int closed;
    struct buffer *buffers;

    FT_Library ft;
    FT_Face face;
    double font_size; // Logical pixels
    int face_scale;   // Scale the face is currently sized for

    uint32_t red, green, blue, alpha;
};

// --- Outputs (for monitor selection and the scale factor) -----------------

static void output_geometry(void *data, struct wl_output *wl, int32_t x,
                            int32_t y, int32_t phys_w, int32_t phys_h,
                            int32_t subpixel, const char *make,
                            const char *model, int32_t transform)
{
    (void)wl, (void)phys_w, (void)phys_h;
    (void)subpixel, (void)make, (void)model, (void)transform;
    struct output *o = data;
    if (!o->xdg) { // xdg-output gives a better position
        o->x = x;
        o->y = y;
    }
}

static void output_mode(void *data, struct wl_output *wl, uint32_t flags,
                        int32_t width, int32_t height, int32_t refresh)
{
    (void)data, (void)wl, (void)flags, (void)width, (void)height;
    (void)refresh;
}

static void output_done(void *data, struct wl_output *wl)
{
    (void)data, (void)wl;
}

static void output_scale(void *data, struct wl_output *wl, int32_t factor)
{
    (void)wl;
    ((struct output *)data)->scale = factor > 0 ? factor : 1;
}

static const struct wl_output_listener output_listener = {
    .geometry = output_geometry,
    .mode = output_mode,
    .done = output_done,
    .scale = output_scale,
};

static void xdg_output_position(void *data, struct zxdg_output_v1 *xdg,
                                int32_t x, int32_t y)
{
    (void)xdg;
    struct output *o = data;
    o->x = x;
    o->y = y;
}

static void xdg_output_size(void *data, struct zxdg_output_v1 *xdg,
                            int32_t width, int32_t height)
{
    (void)data, (void)xdg, (void)width, (void)height;
}

static void xdg_output_done(void *data, struct zxdg_output_v1 *xdg)
{
    (void)data, (void)xdg;
}

static void xdg_output_text(void *data, struct zxdg_output_v1 *xdg,
                            const char *text)
{
    (void)data, (void)xdg, (void)text;
}

static const struct zxdg_output_v1_listener xdg_output_listener = {
    .logical_position = xdg_output_position,
    .logical_size = xdg_output_size,
    .done = xdg_output_done,
    .name = xdg_output_text,
    .description = xdg_output_text,
};

// Asks for the output's position, if the compositor supports xdg-output
static void watch_output(struct lucidosd_wayland *osd, struct output *o)
{
    if (osd->output_manager && !o->xdg) {
        o->xdg =
            zxdg_output_manager_v1_get_xdg_output(osd->output_manager, o->wl);
        zxdg_output_v1_add_listener(o->xdg, &xdg_output_listener, o);
    }
}

static void free_output(struct output *o)
{
    if (o->xdg) {
        zxdg_output_v1_destroy(o->xdg);
    }
    wl_output_destroy(o->wl);
    free(o);
}

// The scale to render at when the compositor picks the output: the largest
// of all outputs, since the surface may move between them
static int max_scale(struct lucidosd_wayland *osd)
{
    int scale = 1;
    for (struct output *o = osd->outputs; o; o = o->next) {
        if (o->scale > scale) {
            scale = o->scale;
        }
    }
    return scale;
}

#define MAX_OUTPUTS 32

// The output for monitor (see lucidosd_set_monitor), or NULL to let the
// compositor choose
static struct output *choose_output(struct lucidosd_wayland *osd, int monitor)
{
    struct output *outputs[MAX_OUTPUTS];
    struct lucidosd_rect rects[MAX_OUTPUTS];
    int count = 0;
    for (struct output *o = osd->outputs; o && count < MAX_OUTPUTS;
         o = o->next) {
        outputs[count] = o;
        rects[count++] = (struct lucidosd_rect){o->x, o->y, 0, 0};
    }
    int i = lucidosd_choose_monitor(rects, count, monitor, -1, NULL);
    return i >= 0 ? outputs[i] : NULL;
}

// --- Registry --------------------------------------------------------------

static void registry_global(void *data, struct wl_registry *registry,
                            uint32_t name, const char *interface,
                            uint32_t version)
{
    struct lucidosd_wayland *osd = data;
    if (strcmp(interface, wl_compositor_interface.name) == 0 &&
        version >= 3) {
        osd->compositor =
            wl_registry_bind(registry, name, &wl_compositor_interface, 3);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        osd->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
        osd->layer_shell = wl_registry_bind(
            registry, name, &zwlr_layer_shell_v1_interface, 1);
    } else if (strcmp(interface, zxdg_output_manager_v1_interface.name) ==
               0) {
        osd->output_manager = wl_registry_bind(
            registry, name, &zxdg_output_manager_v1_interface, 1);
        for (struct output *o = osd->outputs; o; o = o->next) {
            watch_output(osd, o);
        }
    } else if (strcmp(interface, wl_output_interface.name) == 0 &&
               version >= 2) {
        struct output *o = calloc(1, sizeof(*o));
        if (!o) {
            return;
        }
        o->name = name;
        o->scale = 1;
        o->wl = wl_registry_bind(registry, name, &wl_output_interface, 2);
        wl_output_add_listener(o->wl, &output_listener, o);
        o->next = osd->outputs;
        osd->outputs = o;
        watch_output(osd, o);
    }
}

static void registry_global_remove(void *data, struct wl_registry *registry,
                                   uint32_t name)
{
    (void)registry;
    struct lucidosd_wayland *osd = data;
    for (struct output **o = &osd->outputs; *o; o = &(*o)->next) {
        if ((*o)->name == name) {
            struct output *gone = *o;
            *o = gone->next;
            free_output(gone);
            return;
        }
    }
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

// --- Layer surface ---------------------------------------------------------

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t width, uint32_t height)
{
    (void)width, (void)height; // We choose our own size
    struct lucidosd_wayland *osd = data;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    osd->configured = 1;
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls)
{
    (void)ls;
    ((struct lucidosd_wayland *)data)->closed = 1;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_configure,
    .closed = layer_closed,
};

static void destroy_surface(struct lucidosd_wayland *osd)
{
    if (osd->layer_surface) {
        zwlr_layer_surface_v1_destroy(osd->layer_surface);
        osd->layer_surface = NULL;
    }
    if (osd->surface) {
        wl_surface_destroy(osd->surface);
        osd->surface = NULL;
    }
    osd->surface_output = 0;
    osd->configured = 0;
    osd->closed = 0;
}

static int create_surface(struct lucidosd_wayland *osd, struct output *output)
{
    osd->surface = wl_compositor_create_surface(osd->compositor);
    if (!osd->surface) {
        return 0;
    }
    // Empty input region: clicks go to whatever is underneath
    struct wl_region *empty = wl_compositor_create_region(osd->compositor);
    wl_surface_set_input_region(osd->surface, empty);
    wl_region_destroy(empty);

    osd->layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        osd->layer_shell, osd->surface, output ? output->wl : NULL,
        ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "lucidosd");
    if (!osd->layer_surface) {
        return 0;
    }
    osd->surface_output = output ? output->name : 0;
    zwlr_layer_surface_v1_add_listener(osd->layer_surface, &layer_listener,
                                       osd);
    zwlr_layer_surface_v1_set_keyboard_interactivity(osd->layer_surface, 0);
    return 1;
}

// --- Buffers ---------------------------------------------------------------

static void buffer_release(void *data, struct wl_buffer *wl)
{
    (void)wl;
    ((struct buffer *)data)->busy = 0;
}

static const struct wl_buffer_listener buffer_listener = {
    .release = buffer_release,
};

static void free_buffer(struct buffer *buf)
{
    wl_buffer_destroy(buf->wl);
    munmap(buf->data, buf->size);
    free(buf);
}

// Frees buffers the compositor has finished with
static void free_released_buffers(struct lucidosd_wayland *osd)
{
    struct buffer **b = &osd->buffers;
    while (*b) {
        if (!(*b)->busy) {
            struct buffer *done = *b;
            *b = done->next;
            free_buffer(done);
        } else {
            b = &(*b)->next;
        }
    }
}

static struct buffer *create_buffer(struct lucidosd_wayland *osd, int width,
                                    int height)
{
    int stride = width * 4;
    size_t size = (size_t)stride * height;
    int fd = memfd_create("lucidosd", MFD_CLOEXEC);
    if (fd < 0) {
        return NULL;
    }
    if (ftruncate(fd, (off_t)size) < 0) {
        close(fd);
        return NULL;
    }
    void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        close(fd);
        return NULL;
    }
    struct buffer *buf = calloc(1, sizeof(*buf));
    if (!buf) {
        munmap(data, size);
        close(fd);
        return NULL;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(osd->shm, fd, (int)size);
    buf->wl = wl_shm_pool_create_buffer(pool, 0, width, height, stride,
                                        WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    wl_buffer_add_listener(buf->wl, &buffer_listener, buf);
    buf->data = data;
    buf->size = size;
    buf->next = osd->buffers;
    osd->buffers = buf;
    return buf;
}

// --- Text ------------------------------------------------------------------

static int open_face(struct lucidosd_wayland *osd, const char *font_name,
                     FT_Face *face)
{
    // Ask for the requested family first, falling back to any monospace
    // font (to match the other backends)
    FcPattern *pattern = FcPatternCreate();
    if (!pattern) {
        return 0;
    }
    FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)font_name);
    FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)"monospace");
    FcConfigSubstitute(NULL, pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    FcResult result;
    FcPattern *match = FcFontMatch(NULL, pattern, &result);
    FcPatternDestroy(pattern);
    if (!match) {
        return 0;
    }

    FcChar8 *file = NULL;
    int index = 0;
    int ok = 0;
    if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch) {
        FcPatternGetInteger(match, FC_INDEX, 0, &index);
        ok = FT_New_Face(osd->ft, (const char *)file, index, face) == 0;
    }
    FcPatternDestroy(match);
    return ok;
}

// Iterates over the code points of a line, calling fn for each glyph with
// the pen position. Returns the line's advance width.
typedef void (*glyph_fn)(struct lucidosd_wayland *osd, FT_GlyphSlot slot,
                         int pen_x, void *ctx);

static int walk_line(struct lucidosd_wayland *osd, const char *line, int len,
                     FT_Int32 load_flags, glyph_fn fn, void *ctx)
{
    int pen_x = 0;
    while (len > 0) {
        FcChar32 ch;
        int used = FcUtf8ToUcs4((const FcChar8 *)line, &ch, len);
        if (used <= 0) {
            break;
        }
        line += used;
        len -= used;
        FT_UInt index = FT_Get_Char_Index(osd->face, ch);
        if (FT_Load_Glyph(osd->face, index, load_flags) != 0) {
            continue;
        }
        if (fn) {
            fn(osd, osd->face->glyph, pen_x, ctx);
        }
        pen_x += (int)(osd->face->glyph->advance.x >> 6);
    }
    return pen_x;
}

struct render_ctx {
    uint32_t *pixels;
    int width, height;
    int origin_x, baseline;
};

// Composites one glyph's coverage over the buffer (premultiplied ARGB)
static void draw_glyph(struct lucidosd_wayland *osd, FT_GlyphSlot slot,
                       int pen_x, void *data)
{
    struct render_ctx *ctx = data;
    FT_Bitmap *bm = &slot->bitmap;
    int x0 = ctx->origin_x + pen_x + slot->bitmap_left;
    int y0 = ctx->baseline - slot->bitmap_top;

    for (unsigned int row = 0; row < bm->rows; row++) {
        int y = y0 + (int)row;
        if (y < 0 || y >= ctx->height) {
            continue;
        }
        const unsigned char *src = bm->buffer + (int)row * bm->pitch;
        for (unsigned int col = 0; col < bm->width; col++) {
            int x = x0 + (int)col;
            if (x < 0 || x >= ctx->width || !src[col]) {
                continue;
            }
            uint32_t a = src[col] * osd->alpha / 255;
            uint32_t *dst = &ctx->pixels[y * ctx->width + x];
            uint32_t d = *dst;
            uint32_t inv = 255 - a;
            uint32_t out_a = a + ((d >> 24) & 0xFF) * inv / 255;
            uint32_t out_r =
                osd->red * a / 255 + ((d >> 16) & 0xFF) * inv / 255;
            uint32_t out_g =
                osd->green * a / 255 + ((d >> 8) & 0xFF) * inv / 255;
            uint32_t out_b = osd->blue * a / 255 + (d & 0xFF) * inv / 255;
            *dst = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
        }
    }
}

int lucidosd_wayland_show(struct lucidosd_wayland *osd, const char *message,
                          lucidosd_position_t pos, int offset_x, int offset_y,
                          int monitor)
{
    // Pick up output changes and buffer releases
    if (wl_display_roundtrip(osd->display) < 0) {
        return -4;
    }
    free_released_buffers(osd);

    // A layer surface stays on the output it was made for, so a change of
    // output needs a new surface
    struct output *output = choose_output(osd, monitor);
    if (osd->closed || (osd->surface &&
                        osd->surface_output != (output ? output->name : 0))) {
        destroy_surface(osd);
    }

    int scale = output ? output->scale : max_scale(osd);
    if (scale != osd->face_scale) {
        FT_Set_Pixel_Sizes(osd->face, 0,
                           (FT_UInt)(osd->font_size * scale + 0.5));
        osd->face_scale = scale;
    }
    FT_Size_Metrics *metrics = &osd->face->size->metrics;
    int ascent = (int)(metrics->ascender >> 6);
    int line_height = (int)((metrics->ascender - metrics->descender) >> 6);

    // Measure the lines (in buffer pixels)
    int text_w = 0, lines = 0;
    const char *line = message;
    for (;;) {
        const char *nl = strchr(line, '\n');
        int len = nl ? (int)(nl - line) : (int)strlen(line);
        int w = walk_line(osd, line, len, FT_LOAD_DEFAULT, NULL, NULL);
        if (w > text_w) {
            text_w = w;
        }
        lines++;
        if (!nl) {
            break;
        }
        line = nl + 1;
    }

    // Surface size in logical pixels; the buffer must be a whole multiple
    int pad = LUCIDOSD_PADDING * scale;
    int width = (text_w + pad * 2 + scale - 1) / scale;
    int height = (lines * line_height + pad * 2 + scale - 1) / scale;
    int buf_w = width * scale, buf_h = height * scale;

    struct buffer *buf = create_buffer(osd, buf_w, buf_h);
    if (!buf) {
        return -4;
    }
    memset(buf->data, 0, buf->size); // Fully transparent
    struct render_ctx ctx = {buf->data, buf_w, buf_h, pad, pad + ascent};
    line = message;
    for (;;) {
        const char *nl = strchr(line, '\n');
        int len = nl ? (int)(nl - line) : (int)strlen(line);
        walk_line(osd, line, len, FT_LOAD_RENDER, draw_glyph, &ctx);
        if (!nl) {
            break;
        }
        line = nl + 1;
        ctx.baseline += line_height;
    }

    if (!osd->surface && !create_surface(osd, output)) {
        destroy_surface(osd);
        return -4;
    }

    // Anchor to the edges for this position; unanchored axes are centred
    int col = (int)pos % 3, row = (int)pos / 3;
    if (pos < OSD_TOP_LEFT || pos > OSD_BOTTOM_RIGHT) {
        col = row = 1; // Unknown positions fall back to the centre
    }
    uint32_t anchor = 0;
    if (col == 0) {
        anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
    } else if (col == 2) {
        anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    }
    if (row == 0) {
        anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
    } else if (row == 2) {
        anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
    }
    zwlr_layer_surface_v1_set_anchor(osd->layer_surface, anchor);
    zwlr_layer_surface_v1_set_margin(osd->layer_surface, offset_y, offset_x,
                                     offset_y, offset_x);
    zwlr_layer_surface_v1_set_size(osd->layer_surface, (uint32_t)width,
                                   (uint32_t)height);

    if (!osd->configured) {
        // The first commit has no buffer; wait for the compositor's
        // configure before attaching one
        wl_surface_commit(osd->surface);
        while (!osd->configured && !osd->closed) {
            if (wl_display_dispatch(osd->display) < 0) {
                return -4;
            }
        }
        if (osd->closed) {
            destroy_surface(osd);
            return -4;
        }
    }

    wl_surface_set_buffer_scale(osd->surface, scale);
    wl_surface_attach(osd->surface, buf->wl, 0, 0);
    wl_surface_damage(osd->surface, 0, 0, INT32_MAX, INT32_MAX);
    buf->busy = 1;
    wl_surface_commit(osd->surface);

    // Make sure the compositor has processed it before returning
    return wl_display_roundtrip(osd->display) < 0 ? -4 : 0;
}

void lucidosd_wayland_hide(struct lucidosd_wayland *osd)
{
    // Destroying the surface unmaps it; the next show makes a new one
    if (osd->surface) {
        destroy_surface(osd);
        wl_display_roundtrip(osd->display);
    }
}

static void set_rgba(struct lucidosd_wayland *osd, uint32_t color)
{
    osd->red = (color >> 24) & 0xFF;
    osd->green = (color >> 16) & 0xFF;
    osd->blue = (color >> 8) & 0xFF;
    osd->alpha = color & 0xFF;
}

int lucidosd_wayland_set_color(struct lucidosd_wayland *osd, uint32_t color)
{
    set_rgba(osd, color);
    return 0;
}

int lucidosd_wayland_set_font(struct lucidosd_wayland *osd,
                              const char *font_name, double font_size)
{
    FT_Face face;
    if (!open_face(osd, font_name, &face)) {
        return -4;
    }
    if (osd->face) {
        FT_Done_Face(osd->face);
    }
    osd->face = face;
    osd->font_size = font_size;
    osd->face_scale = 0; // Sized on the next show
    return 0;
}

// --- Init / cleanup --------------------------------------------------------

static void free_osd(struct lucidosd_wayland *osd)
{
    if (!osd) {
        return;
    }
    if (osd->display) {
        destroy_surface(osd);
        while (osd->buffers) {
            struct buffer *b = osd->buffers;
            osd->buffers = b->next;
            free_buffer(b);
        }
        while (osd->outputs) {
            struct output *o = osd->outputs;
            osd->outputs = o->next;
            free_output(o);
        }
        if (osd->output_manager) {
            zxdg_output_manager_v1_destroy(osd->output_manager);
        }
        // Version 1 objects without a destructor request: destroy the
        // proxies only
        if (osd->layer_shell) {
            wl_proxy_destroy((struct wl_proxy *)osd->layer_shell);
        }
        if (osd->shm) {
            wl_proxy_destroy((struct wl_proxy *)osd->shm);
        }
        if (osd->compositor) {
            wl_proxy_destroy((struct wl_proxy *)osd->compositor);
        }
        if (osd->registry) {
            wl_registry_destroy(osd->registry);
        }
        wl_display_flush(osd->display);
        wl_display_disconnect(osd->display);
    }
    if (osd->face) {
        FT_Done_Face(osd->face);
    }
    if (osd->ft) {
        FT_Done_FreeType(osd->ft);
    }
    free(osd);
}

int lucidosd_wayland_create(struct lucidosd_wayland **result, uint32_t color,
                            const char *font_name, double font_size)
{
    struct lucidosd_wayland *osd = calloc(1, sizeof(*osd));
    if (!osd) {
        return -4;
    }
    set_rgba(osd, color);

    osd->display = wl_display_connect(NULL);
    if (!osd->display) {
        free_osd(osd);
        return -6; // No Wayland display
    }
    osd->registry = wl_display_get_registry(osd->display);
    wl_registry_add_listener(osd->registry, &registry_listener, osd);
    // Two roundtrips: one for the globals, one for the outputs' scales and
    // positions
    if (wl_display_roundtrip(osd->display) < 0 ||
        wl_display_roundtrip(osd->display) < 0) {
        free_osd(osd);
        return -6;
    }
    if (!osd->compositor || !osd->shm || !osd->layer_shell) {
        free_osd(osd);
        return -6; // The compositor doesn't support layer-shell
    }

    if (FT_Init_FreeType(&osd->ft) != 0 ||
        lucidosd_wayland_set_font(osd, font_name, font_size) != 0) {
        free_osd(osd);
        return -4;
    }

    *result = osd;
    return 0;
}

int lucidosd_wayland_monitor_count(struct lucidosd_wayland *osd)
{
    if (wl_display_roundtrip(osd->display) < 0) {
        return -4;
    }
    int count = 0;
    for (struct output *o = osd->outputs; o; o = o->next) {
        count++;
    }
    return count;
}

void lucidosd_wayland_destroy(struct lucidosd_wayland *osd)
{
    free_osd(osd);
}
