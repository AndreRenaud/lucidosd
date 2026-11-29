// Win32 backend for LucidOSD.
//
// The OSD is a topmost, click-through, non-activating layered window. Text
// is rendered with grayscale antialiasing into a 32-bit DIB, converted into
// premultiplied per-pixel alpha (coverage x requested alpha) and handed to
// UpdateLayeredWindow. The system retains that bitmap, so no WM_PAINT
// handling is needed.
//
// Each OSD's window is owned by a dedicated thread which runs the message
// loop. This keeps the window responsive (Windows would otherwise mark it as
// "not responding") while the calling application sleeps or does other
// work, and runs the display timeout. The public functions send a message to
// that thread and wait for it to be handled, so they may be called from any
// thread, and the thread handles them one at a time.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdlib.h>
#include <string.h>

#include "lucidosd_internal.h"

#define WM_LUCIDOSD_TEXT (WM_APP + 1)
#define WM_LUCIDOSD_QUIT (WM_APP + 2)
#define WM_LUCIDOSD_SET_COLOR (WM_APP + 3)   // wparam: RGBA colour
#define WM_LUCIDOSD_SET_FONT (WM_APP + 4)    // lparam: struct font_request *
#define WM_LUCIDOSD_SET_OFFSET (WM_APP + 5)  // wparam: x, lparam: y
#define WM_LUCIDOSD_SET_MONITOR (WM_APP + 6) // wparam: monitor

#define TIMEOUT_TIMER_ID 1

static const wchar_t k_class_name[] = L"LucidOSDWindow";

// The fields below init_ok are only used on the OSD thread (after init)
struct lucidosd {
    HANDLE thread;
    HANDLE ready;
    HWND hwnd;
    int init_ok;

    HFONT font;
    BYTE red, green, blue, alpha;
    wchar_t font_name[LF_FACESIZE];
    double font_size; // Logical pixels (at 96 DPI)
    UINT font_dpi;    // DPI the current font was created for
    int offset_x, offset_y;
    int monitor; // See lucidosd_set_monitor()

    // The text (and bar) on the screen, to draw again after a change
    wchar_t *text;
    double bar;
    lucidosd_position_t pos;
    int visible;
};

// Fallback when the requested font isn't installed (present since Vista)
static const wchar_t k_fallback_font[] = L"Consolas";

static int CALLBACK font_exists_proc(const LOGFONTW *lf,
                                     const TEXTMETRICW *tm, DWORD type,
                                     LPARAM found)
{
    (void)lf;
    (void)tm;
    (void)type;
    *(int *)found = 1;
    return 0; // Stop enumerating
}

static int font_exists(const wchar_t *name)
{
    if (!name[0]) {
        return 0;
    }
    LOGFONTW lf;
    memset(&lf, 0, sizeof(lf));
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(lf.lfFaceName, name, LF_FACESIZE - 1);
    int found = 0;
    HDC dc = GetDC(NULL);
    EnumFontFamiliesExW(dc, &lf, font_exists_proc, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

// Makes the calling (OSD) thread per-monitor DPI aware, so it works in
// physical pixels and text stays sharp on HiDPI screens. Only this thread is
// affected, not the host application. Needs Windows 10 1607 or later; older
// systems keep the default (bitmap-scaled) behaviour.
static void make_thread_dpi_aware(void)
{
    typedef HANDLE(WINAPI * set_context_fn)(HANDLE);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    set_context_fn set_context =
        user32 ? (set_context_fn)(void (*)(void))GetProcAddress(
                     user32, "SetThreadDpiAwarenessContext")
               : NULL;
    if (set_context) {
        // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
        set_context((HANDLE)(INT_PTR)-4);
    }
}

struct monitor_list {
    int count;
    int primary;
    HMONITOR handles[LUCIDOSD_MAX_MONITORS];
    struct lucidosd_rect rects[LUCIDOSD_MAX_MONITORS];
};

static BOOL CALLBACK add_monitor(HMONITOR monitor, HDC dc, LPRECT rect,
                                 LPARAM data)
{
    (void)dc, (void)rect;
    struct monitor_list *list = (struct monitor_list *)data;
    MONITORINFO info;
    info.cbSize = sizeof(info);
    if (list->count < LUCIDOSD_MAX_MONITORS &&
        GetMonitorInfoW(monitor, &info)) {
        if (info.dwFlags & MONITORINFOF_PRIMARY) {
            list->primary = list->count;
        }
        list->handles[list->count] = monitor;
        list->rects[list->count] = (struct lucidosd_rect){
            info.rcMonitor.left, info.rcMonitor.top,
            info.rcMonitor.right - info.rcMonitor.left,
            info.rcMonitor.bottom - info.rcMonitor.top};
        list->count++;
    }
    return TRUE;
}

// The monitor that shows the OSD (see lucidosd_set_monitor). NULL if there
// are none: the callers then use the primary monitor's DPI and work area.
static HMONITOR choose_monitor(int monitor)
{
    struct monitor_list list;
    memset(&list, 0, sizeof(list));
    EnumDisplayMonitors(NULL, NULL, add_monitor, (LPARAM)&list);
    POINT cursor;
    int pointer[2], *have_pointer = NULL;
    if (monitor == LUCIDOSD_MONITOR_POINTER && GetCursorPos(&cursor)) {
        pointer[0] = cursor.x;
        pointer[1] = cursor.y;
        have_pointer = pointer;
    }
    return list.count
               ? list.handles[lucidosd_choose_monitor(list.rects, list.count,
                                                      monitor, list.primary,
                                                      have_pointer)]
               : NULL;
}

// DPI of a monitor
static UINT monitor_dpi(HMONITOR monitor)
{
    typedef HRESULT(WINAPI * get_dpi_fn)(HMONITOR, int, UINT *, UINT *);
    static get_dpi_fn get_dpi = NULL;
    static int looked_up = 0;
    if (!looked_up) {
        HMODULE shcore = LoadLibraryW(L"shcore.dll");
        if (shcore) {
            get_dpi = (get_dpi_fn)(void (*)(void))GetProcAddress(
                shcore, "GetDpiForMonitor");
        }
        looked_up = 1;
    }

    UINT dpi_x = 0, dpi_y = 0;
    if (get_dpi &&
        SUCCEEDED(
            get_dpi(monitor, 0 /* MDT_EFFECTIVE_DPI */, &dpi_x, &dpi_y)) &&
        dpi_y) {
        return dpi_y;
    }
    HDC dc = GetDC(NULL);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    return dpi > 0 ? (UINT)dpi : 96;
}

// (Re)creates the font if the DPI has changed. Runs on the OSD thread.
static int update_font(struct lucidosd *osd, UINT dpi)
{
    if (osd->font && osd->font_dpi == dpi) {
        return 1;
    }
    int px = (int)(osd->font_size * dpi / 96.0 + 0.5);
    HFONT font = CreateFontW(-(px > 0 ? px : 1), 0, 0, 0, FW_NORMAL, FALSE,
                             FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                             FIXED_PITCH | FF_MODERN, osd->font_name);
    if (!font) {
        return 0;
    }
    if (osd->font) {
        DeleteObject(osd->font);
    }
    osd->font = font;
    osd->font_dpi = dpi;
    return 1;
}

struct text_request {
    const wchar_t *text;
    double bar; // LUCIDOSD_NO_BAR, or 0 to 1
    lucidosd_position_t pos;
    int duration_ms;
};

struct font_request {
    wchar_t name[LF_FACESIZE];
    double size;
};

// Sets the font name, falling back to a monospace font when the requested
// one isn't installed (matching the other backends). The fixed-pitch
// request in update_font covers systems without Consolas. font_name's last
// character stays 0 (from calloc).
static void set_font_name(struct lucidosd *osd, const wchar_t *name)
{
    if (!font_exists(name)) {
        name = k_fallback_font;
    }
    if (name != osd->font_name) {
        wcsncpy(osd->font_name, name, LF_FACESIZE - 1);
    }
}

static void set_rgba(struct lucidosd *osd, uint32_t color)
{
    osd->red = (color >> 24) & 0xFF;
    osd->green = (color >> 16) & 0xFF;
    osd->blue = (color >> 8) & 0xFF;
    osd->alpha = color & 0xFF;
}

static wchar_t *utf8_to_wide(const char *str)
{
    int len =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str, -1, NULL, 0);
    if (len <= 0) {
        return NULL;
    }
    wchar_t *wide = malloc(len * sizeof(wchar_t));
    if (!wide) {
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str, -1, wide,
                            len) <= 0) {
        free(wide);
        return NULL;
    }
    return wide;
}

// Render text into the layered window. Runs on the OSD thread.
static int render_text(struct lucidosd *osd, const wchar_t *text, double bar,
                       lucidosd_position_t pos)
{
    const UINT dt_flags = DT_LEFT | DT_TOP | DT_NOPREFIX | DT_EXPANDTABS;
    int ret = LUCIDOSD_ERROR_SYSTEM;

    // Work in physical pixels, scaled for the monitor's DPI
    HMONITOR monitor = choose_monitor(osd->monitor);
    UINT dpi = monitor_dpi(monitor);
    if (!update_font(osd, dpi)) {
        return LUCIDOSD_ERROR_SYSTEM;
    }
    int pad = MulDiv(LUCIDOSD_PADDING, (int)dpi, 96);
    int margin_x = MulDiv(osd->offset_x, (int)dpi, 96);
    int margin_y = MulDiv(osd->offset_y, (int)dpi, 96);

    HDC screen_dc = GetDC(NULL);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HGDIOBJ old_font = SelectObject(mem_dc, osd->font);

    // Measure the (possibly multi-line) text
    RECT text_rect = {0, 0, 0, 0};
    DrawTextW(mem_dc, text, -1, &text_rect, dt_flags | DT_CALCRECT);
    TEXTMETRICW tm;
    GetTextMetricsW(mem_dc, &tm);
    if (text_rect.bottom <= 0) {
        text_rect.bottom = tm.tmHeight; // Empty strings still occupy one line
    }
    struct lucidosd_rect bar_rect;
    int content_w =
        bar >= 0 ? lucidosd_bar_place(text_rect.right, text_rect.bottom,
                                      tm.tmHeight, pad, &bar_rect)
                 : text_rect.right;

    int win_w = content_w + pad * 2;
    int win_h = text_rect.bottom + pad * 2;

    // 32-bit, top-down
    BITMAPINFO bmi = {.bmiHeader = {sizeof(BITMAPINFOHEADER), win_w, -win_h,
                                    1, 32, BI_RGB}};

    void *bits = NULL;
    HBITMAP dib =
        CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!dib || !bits) {
        goto out;
    }
    HGDIOBJ old_bitmap = SelectObject(mem_dc, dib);

    // Draw white text on black; the result is the per-pixel coverage
    memset(bits, 0, (size_t)win_w * win_h * 4);
    SetBkMode(mem_dc, TRANSPARENT);
    SetTextColor(mem_dc, RGB(255, 255, 255));
    RECT draw_rect = {pad, pad, pad + text_rect.right,
                      pad + text_rect.bottom};
    DrawTextW(mem_dc, text, -1, &draw_rect, dt_flags);
    struct lucidosd_rect rects[5];
    int count = bar >= 0 ? lucidosd_bar_rects(bar, bar_rect, rects) : 0;
    for (int i = 0; i < count; i++) {
        RECT r = {rects[i].x, rects[i].y, rects[i].x + rects[i].w,
                  rects[i].y + rects[i].h};
        FillRect(mem_dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
    }
    GdiFlush();

    // Convert coverage into premultiplied BGRA in the requested colour
    uint32_t *px = bits;
    for (size_t i = 0; i < (size_t)win_w * win_h; i++) {
        uint32_t p = px[i];
        uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
        uint32_t cov = r > g ? (r > b ? r : b) : (g > b ? g : b);
        uint32_t a = cov * osd->alpha / 255;
        px[i] = (a << 24) | ((osd->red * a / 255) << 16) |
                ((osd->green * a / 255) << 8) | (osd->blue * a / 255);
    }

    // Place the window within the monitor's work area
    MONITORINFO info;
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &info.rcWork, 0);
    }
    RECT *work = &info.rcWork;
    struct lucidosd_rect area = {work->left, work->top,
                                 work->right - work->left,
                                 work->bottom - work->top};
    int x, y;
    lucidosd_place(pos, area, win_w, win_h, margin_x, margin_y, &x, &y);
    POINT dst = {x, y};

    POINT src = {0, 0};
    SIZE size = {win_w, win_h};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (UpdateLayeredWindow(osd->hwnd, screen_dc, &dst, &size, mem_dc, &src,
                            0, &blend, ULW_ALPHA)) {
        SetWindowPos(osd->hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                         SWP_SHOWWINDOW);
        ret = 0;
    }

    SelectObject(mem_dc, old_bitmap);
    DeleteObject(dib);
out:
    SelectObject(mem_dc, old_font);
    DeleteDC(mem_dc);
    ReleaseDC(NULL, screen_dc);
    return ret;
}

// Draws the text again after a change, if it is on the screen
static int redraw(struct lucidosd *osd)
{
    return osd->visible ? render_text(osd, osd->text, osd->bar, osd->pos) : 0;
}

static LRESULT CALLBACK osd_wndproc(HWND hwnd, UINT msg, WPARAM wparam,
                                    LPARAM lparam)
{
    struct lucidosd *osd =
        (struct lucidosd *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_LUCIDOSD_TEXT: {
        const struct text_request *req = (const struct text_request *)lparam;
        wchar_t *copy = _wcsdup(req->text);
        if (!copy) {
            return LUCIDOSD_ERROR_SYSTEM;
        }
        int ret = render_text(osd, copy, req->bar, req->pos);
        if (ret != 0) {
            free(copy);
            return ret;
        }
        free(osd->text);
        osd->text = copy;
        osd->bar = req->bar;
        osd->pos = req->pos;
        osd->visible = 1;
        if (req->duration_ms > 0) {
            // Replaces a timer that is already running
            SetTimer(hwnd, TIMEOUT_TIMER_ID, (UINT)req->duration_ms, NULL);
        } else {
            KillTimer(hwnd, TIMEOUT_TIMER_ID);
        }
        return 0;
    }
    case WM_TIMER:
        if (wparam == TIMEOUT_TIMER_ID) {
            KillTimer(hwnd, TIMEOUT_TIMER_ID);
            ShowWindow(hwnd, SW_HIDE);
            osd->visible = 0;
            return 0;
        }
        break;
    case WM_LUCIDOSD_SET_COLOR:
        set_rgba(osd, (uint32_t)wparam);
        return redraw(osd);
    case WM_LUCIDOSD_SET_FONT: {
        const struct font_request *req = (const struct font_request *)lparam;
        set_font_name(osd, req->name);
        osd->font_size = req->size;
        osd->font_dpi = 0; // Make update_font create a new font
        if (!update_font(osd, monitor_dpi(choose_monitor(osd->monitor)))) {
            return LUCIDOSD_ERROR_SYSTEM;
        }
        return redraw(osd);
    }
    case WM_LUCIDOSD_SET_OFFSET:
        osd->offset_x = (int)wparam;
        osd->offset_y = (int)lparam;
        return redraw(osd);
    case WM_LUCIDOSD_SET_MONITOR:
        osd->monitor = (int)(INT_PTR)wparam;
        return redraw(osd);
    case WM_LUCIDOSD_QUIT:
        DestroyWindow(hwnd);
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static DWORD WINAPI osd_thread(LPVOID param)
{
    struct lucidosd *osd = param;
    HINSTANCE inst = GetModuleHandleW(NULL);

    make_thread_dpi_aware();

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = osd_wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = k_class_name;
    // Registration fails harmlessly if the class already exists (re-init)
    RegisterClassExW(&wc);

    osd->hwnd =
        CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST |
                            WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                        k_class_name, L"LucidOSD", WS_POPUP, 0, 0, 1, 1, NULL,
                        NULL, inst, NULL);
    if (osd->hwnd) {
        SetWindowLongPtrW(osd->hwnd, GWLP_USERDATA, (LONG_PTR)osd);
        set_font_name(osd, osd->font_name);
        update_font(osd, monitor_dpi(choose_monitor(osd->monitor)));
    }
    osd->init_ok = osd->hwnd && osd->font;
    if (!osd->init_ok && osd->hwnd) {
        DestroyWindow(osd->hwnd);
        osd->hwnd = NULL;
    }
    SetEvent(osd->ready);
    if (!osd->init_ok) {
        if (osd->font) {
            DeleteObject(osd->font);
        }
        return 1;
    }

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(osd->font);
    return 0;
}

static void free_osd(struct lucidosd *osd)
{
    if (osd->thread) {
        CloseHandle(osd->thread);
    }
    if (osd->ready) {
        CloseHandle(osd->ready);
    }
    free(osd->text);
    free(osd);
}

// Converts a UTF-8 font name, leaving it empty (so the fallback font is
// used) if it is too long or invalid
static void font_name_to_wide(const char *name, wchar_t out[LF_FACESIZE])
{
    if (!MultiByteToWideChar(CP_UTF8, 0, name, -1, out, LF_FACESIZE)) {
        out[0] = L'\0';
    }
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
    set_rgba(osd, color);
    osd->font_size = font_size;
    osd->offset_x = osd->offset_y = LUCIDOSD_DEFAULT_OFFSET;
    osd->monitor = LUCIDOSD_MONITOR_PRIMARY;
    font_name_to_wide(font_name, osd->font_name);

    osd->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!osd->ready) {
        free_osd(osd);
        return LUCIDOSD_ERROR_SYSTEM;
    }
    osd->thread = CreateThread(NULL, 0, osd_thread, osd, 0, NULL);
    if (!osd->thread) {
        free_osd(osd);
        return LUCIDOSD_ERROR_SYSTEM;
    }

    WaitForSingleObject(osd->ready, INFINITE);
    if (!osd->init_ok) {
        WaitForSingleObject(osd->thread, INFINITE);
        free_osd(osd);
        return LUCIDOSD_ERROR_SYSTEM; // Failed to create window
    }

    *result = osd;
    return 0;
}

// Shows message, and a bar after it unless bar is LUCIDOSD_NO_BAR
static lucidosd_result_t show_new(lucidosd_t *osd, const char *message,
                                  double bar, lucidosd_position_t pos,
                                  int duration_ms)
{
    wchar_t *wide = utf8_to_wide(message);
    if (!wide) {
        return LUCIDOSD_ERROR_INVALID_UTF8; // Not valid UTF-8
    }
    // SendMessage blocks until the OSD thread has rendered the text
    struct text_request req = {wide, bar, pos, duration_ms};
    int ret = (int)SendMessageW(osd->hwnd, WM_LUCIDOSD_TEXT, 0, (LPARAM)&req);
    free(wide);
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
    return (int)SendMessageW(osd->hwnd, WM_LUCIDOSD_SET_COLOR, (WPARAM)color,
                             0);
}

lucidosd_result_t lucidosd_set_font(lucidosd_t *osd, const char *font_name,
                                    double font_size)
{
    int ret = lucidosd_check_font(osd, font_name, font_size);
    if (ret) {
        return ret;
    }
    struct font_request req;
    font_name_to_wide(font_name, req.name);
    req.size = font_size;
    return (int)SendMessageW(osd->hwnd, WM_LUCIDOSD_SET_FONT, 0,
                             (LPARAM)&req);
}

lucidosd_result_t lucidosd_set_offset(lucidosd_t *osd, int x, int y)
{
    int ret = lucidosd_check(osd, x < 0 || y < 0);
    return ret ? ret
               : (int)SendMessageW(osd->hwnd, WM_LUCIDOSD_SET_OFFSET,
                                   (WPARAM)x, (LPARAM)y);
}

lucidosd_result_t lucidosd_set_monitor(lucidosd_t *osd, int monitor)
{
    int ret = lucidosd_check(osd, monitor < LUCIDOSD_MONITOR_POINTER);
    return ret ? ret
               : (int)SendMessageW(osd->hwnd, WM_LUCIDOSD_SET_MONITOR,
                                   (WPARAM)(INT_PTR)monitor, 0);
}

int lucidosd_monitor_count(lucidosd_t *osd)
{
    return osd ? GetSystemMetrics(SM_CMONITORS) : LUCIDOSD_ERROR_NULL_OSD;
}

lucidosd_result_t lucidosd_destroy(lucidosd_t *osd)
{
    if (!osd) {
        return LUCIDOSD_ERROR_NULL_OSD;
    }
    PostMessageW(osd->hwnd, WM_LUCIDOSD_QUIT, 0, 0);
    WaitForSingleObject(osd->thread, INFINITE);
    free_osd(osd);
    return 0;
}
