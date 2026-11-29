// Win32 backend for LucidOSD.
//
// The OSD is a topmost, click-through, non-activating layered window. Text
// is rendered with grayscale antialiasing into a 32-bit DIB, converted into
// premultiplied per-pixel alpha (coverage x requested alpha) and handed to
// UpdateLayeredWindow. The system retains that bitmap, so no WM_PAINT
// handling is needed.
//
// The window is owned by a dedicated thread which runs the message loop.
// This keeps the window responsive (Windows would otherwise mark it as
// "not responding") while the calling application sleeps or does other
// work. The public functions are serialised with a lock, so they may be
// called from any thread.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdlib.h>
#include <string.h>

#include "lucidosd_internal.h"

#define WM_LUCIDOSD_TEXT (WM_APP + 1)
#define WM_LUCIDOSD_QUIT (WM_APP + 2)

static const wchar_t k_class_name[] = L"LucidOSDWindow";

struct lucidosd_win32 {
    HANDLE thread;
    HANDLE ready;
    HWND hwnd;
    HFONT font;
    int init_ok;

    BYTE red, green, blue, alpha;
    wchar_t font_name[LF_FACESIZE];
    double font_size; // Logical pixels (at 96 DPI)
    UINT font_dpi;    // DPI the current font was created for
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

// DPI of the primary monitor, where the OSD is shown
static UINT primary_dpi(void)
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
    POINT origin = {0, 0};
    HMONITOR monitor = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    if (get_dpi && SUCCEEDED(get_dpi(monitor, 0 /* MDT_EFFECTIVE_DPI */,
                                     &dpi_x, &dpi_y)) &&
        dpi_y) {
        return dpi_y;
    }
    HDC dc = GetDC(NULL);
    int dpi = GetDeviceCaps(dc, LOGPIXELSY);
    ReleaseDC(NULL, dc);
    return dpi > 0 ? (UINT)dpi : 96;
}

// (Re)creates the font if the DPI has changed. Runs on the OSD thread.
static int update_font(struct lucidosd_win32 *osd, UINT dpi)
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
    lucidosd_position_t pos;
};

static struct lucidosd_win32 *g_osd = NULL;
static SRWLOCK g_lock = SRWLOCK_INIT;

static wchar_t *utf8_to_wide(const char *str)
{
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str, -1,
                                  NULL, 0);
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
static int render_text(struct lucidosd_win32 *osd, const wchar_t *text,
                       lucidosd_position_t pos)
{
    const UINT dt_flags = DT_LEFT | DT_TOP | DT_NOPREFIX | DT_EXPANDTABS;
    int ret = -4;

    // Work in physical pixels, scaled for the primary monitor's DPI
    UINT dpi = primary_dpi();
    if (!update_font(osd, dpi)) {
        return -4;
    }
    int pad = MulDiv(LUCIDOSD_PADDING, (int)dpi, 96);
    int margin = MulDiv(LUCIDOSD_MARGIN, (int)dpi, 96);

    HDC screen_dc = GetDC(NULL);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HGDIOBJ old_font = SelectObject(mem_dc, osd->font);

    // Measure the (possibly multi-line) text
    RECT text_rect = {0, 0, 0, 0};
    DrawTextW(mem_dc, text, -1, &text_rect, dt_flags | DT_CALCRECT);
    if (text_rect.bottom <= 0) {
        // Empty strings still occupy one line
        TEXTMETRICW tm;
        GetTextMetricsW(mem_dc, &tm);
        text_rect.bottom = tm.tmHeight;
    }

    int win_w = text_rect.right + pad * 2;
    int win_h = text_rect.bottom + pad * 2;

    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = win_w;
    bmi.bmiHeader.biHeight = -win_h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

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
    GdiFlush();

    // Convert coverage into premultiplied BGRA in the requested colour
    uint32_t *px = bits;
    size_t count = (size_t)win_w * win_h;
    for (size_t i = 0; i < count; i++) {
        uint32_t p = px[i];
        uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
        uint32_t cov = r > g ? (r > b ? r : b) : (g > b ? g : b);
        uint32_t a = cov * osd->alpha / 255;
        px[i] = (a << 24) | ((osd->red * a / 255) << 16) |
                ((osd->green * a / 255) << 8) | (osd->blue * a / 255);
    }

    // Place the window within the primary monitor's work area
    RECT work;
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work.left = work.top = 0;
        work.right = GetSystemMetrics(SM_CXSCREEN);
        work.bottom = GetSystemMetrics(SM_CYSCREEN);
    }
    int x, y;
    lucidosd_place(pos, work.left, work.top, work.right - work.left,
                   work.bottom - work.top, win_w, win_h, margin, &x, &y);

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

static LRESULT CALLBACK osd_wndproc(HWND hwnd, UINT msg, WPARAM wparam,
                                    LPARAM lparam)
{
    struct lucidosd_win32 *osd =
        (struct lucidosd_win32 *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_LUCIDOSD_TEXT: {
        const struct text_request *req = (const struct text_request *)lparam;
        return render_text(osd, req->text, req->pos);
    }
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
    struct lucidosd_win32 *osd = param;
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

    osd->hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT |
                                    WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                                    WS_EX_NOACTIVATE,
                                k_class_name, L"LucidOSD", WS_POPUP, 0, 0, 1,
                                1, NULL, NULL, inst, NULL);
    if (osd->hwnd) {
        SetWindowLongPtrW(osd->hwnd, GWLP_USERDATA, (LONG_PTR)osd);

        // Fall back to a monospace font when the requested one isn't
        // installed (matching the other backends). The fixed-pitch request
        // in update_font covers systems without Consolas.
        if (!font_exists(osd->font_name)) {
            wcsncpy(osd->font_name, k_fallback_font, LF_FACESIZE - 1);
        }
        update_font(osd, primary_dpi());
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

static void free_osd(struct lucidosd_win32 *osd)
{
    if (osd->thread) {
        CloseHandle(osd->thread);
    }
    if (osd->ready) {
        CloseHandle(osd->ready);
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

    struct lucidosd_win32 *osd = calloc(1, sizeof(*osd));
    if (!osd) {
        return -4;
    }

    osd->red = (color >> 24) & 0xFF;
    osd->green = (color >> 16) & 0xFF;
    osd->blue = (color >> 8) & 0xFF;
    osd->alpha = color & 0xFF;
    osd->font_size = font_size;
    if (!MultiByteToWideChar(CP_UTF8, 0, font_name, -1, osd->font_name,
                             LF_FACESIZE)) {
        osd->font_name[0] = L'\0'; // Too long/invalid: use the fallback
    }

    osd->ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!osd->ready) {
        free_osd(osd);
        return -4;
    }
    osd->thread = CreateThread(NULL, 0, osd_thread, osd, 0, NULL);
    if (!osd->thread) {
        free_osd(osd);
        return -4;
    }

    WaitForSingleObject(osd->ready, INFINITE);
    if (!osd->init_ok) {
        WaitForSingleObject(osd->thread, INFINITE);
        free_osd(osd);
        return -4; // Failed to create window
    }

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

    wchar_t *wide = utf8_to_wide(message);
    if (!wide) {
        return -3; // Not valid UTF-8
    }

    // SendMessage blocks until the OSD thread has rendered the text
    struct text_request req = {wide, pos};
    LRESULT ret =
        SendMessageW(g_osd->hwnd, WM_LUCIDOSD_TEXT, 0, (LPARAM)&req);
    free(wide);

    return (int)ret;
}

static int cleanup_locked(void)
{
    if (!g_osd) {
        return -1; // Not initialized
    }

    PostMessageW(g_osd->hwnd, WM_LUCIDOSD_QUIT, 0, 0);
    WaitForSingleObject(g_osd->thread, INFINITE);
    free_osd(g_osd);
    g_osd = NULL;
    return 0;
}

int lucidosd_init(uint32_t color, const char *font_name, double font_size)
{
    AcquireSRWLockExclusive(&g_lock);
    int ret = init_locked(color, font_name, font_size);
    ReleaseSRWLockExclusive(&g_lock);
    return ret;
}

int lucidosd_text(const char *message, lucidosd_position_t pos,
                  int duration_ms)
{
    (void)duration_ms; // TODO: not yet implemented

    // Held across SendMessage: the OSD thread never takes this lock
    AcquireSRWLockExclusive(&g_lock);
    int ret = text_locked(message, pos);
    ReleaseSRWLockExclusive(&g_lock);
    return ret;
}

int lucidosd_cleanup(void)
{
    AcquireSRWLockExclusive(&g_lock);
    int ret = cleanup_locked();
    ReleaseSRWLockExclusive(&g_lock);
    return ret;
}
