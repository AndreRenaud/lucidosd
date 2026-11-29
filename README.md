# LucidOSD

LucidOSD is a small C library that shows on-screen display (OSD) text, as on
a television. The text shows above all other windows and does not receive
mouse clicks. LucidOSD is similar to XOSD, but it also operates on macOS,
Windows and Wayland.

## Screenshots

<table>
  <tr>
    <th>Linux (X11, XFCE)</th>
    <th>Windows</th>
    <th>macOS</th>
  </tr>
  <tr>
    <td><img src="docs/screenshots/linux.png" width="260" alt="LucidOSD on Linux"></td>
    <td><img src="docs/screenshots/windows.png" width="260" alt="LucidOSD on Windows"></td>
    <td><img src="docs/screenshots/macos.png" width="260" alt="LucidOSD on macOS"></td>
  </tr>
</table>

## Platforms

| Platform | Backend | Notes |
|---|---|---|
| macOS | Cocoa | Shows on all Spaces and above full-screen apps. |
| Windows | Win32 layered window | Per-monitor DPI aware. |
| Linux | X11 | With a compositor, the text is translucent and antialiased. Without a compositor, the text is opaque and not antialiased. |
| Linux | Wayland | Needs the `wlr-layer-shell` protocol (sway, Hyprland, KDE and other wlroots compositors). |

On Linux, LucidOSD uses Wayland when `WAYLAND_DISPLAY` is set and the
compositor supports `wlr-layer-shell`. If not, it uses X11. GNOME does not
support `wlr-layer-shell`, thus on GNOME LucidOSD uses X11 through XWayland.
To select a backend, set `LUCIDOSD_BACKEND=x11` or `LUCIDOSD_BACKEND=wayland`.

## Build

### Prerequisites

- **macOS**: Xcode Command Line Tools.
- **Linux**: GCC or Clang, `pkg-config`, and the X11 development libraries.
  On Debian or Ubuntu:

  ```bash
  sudo apt install build-essential pkg-config libx11-dev libxext-dev \
      libxrandr-dev libxft-dev libwayland-dev wayland-protocols
  ```

  To build without Wayland, use `make WAYLAND=0`. Then you do not need
  `libwayland-dev` and `wayland-protocols`.
- **Windows**: MinGW-w64, in MSYS2 or as a cross-compiler.

### Compile

```bash
make                                         # macOS or Linux
make OS=Windows CC=x86_64-w64-mingw32-gcc    # Windows, cross-compiled
./example
```

`make` builds the static library `liblucidosd.a` and the `example` program.

### Link

Include `lucidosd.h` and link `liblucidosd.a` with the platform libraries:

```bash
# macOS
cc app.c liblucidosd.a -framework Cocoa -framework QuartzCore -framework CoreText

# Linux (with WAYLAND=0, remove wayland-client and freetype2)
cc app.c liblucidosd.a -pthread $(pkg-config --libs x11 xext xrandr xrender \
    xft fontconfig wayland-client freetype2)

# Windows
x86_64-w64-mingw32-gcc app.c liblucidosd.a -static -pthread -lgdi32 -luser32
```

## Usage

```c
#include <stdio.h>
#include <unistd.h>

#include "lucidosd.h"

int main(void)
{
    // Red text with full opacity, 56 pixels high
    lucidosd_t *osd;
    int ret = lucidosd_create(&osd, 0xFF0000FF, "Monaco", 56.0);
    if (ret != 0) {
        fprintf(stderr, "lucidosd_create failed: %d\n", ret);
        return 1;
    }

    // Show the text for 2 seconds
    lucidosd_text(osd, "Volume 75%", OSD_TOP_CENTER, 2000);
    sleep(3);

    // Show the text until the next change, in green
    lucidosd_set_color(osd, 0x00FF00FF);
    lucidosd_text(osd, "Volume 80%", OSD_TOP_CENTER, 0);
    sleep(3);

    lucidosd_destroy(osd);
    return 0;
}
```

The text shows immediately. You do not need an event loop. Each OSD shows
one text. To show more than one text at the same time, create more than one
OSD.

## API

All functions except `lucidosd_create()` and `lucidosd_bar()` use an OSD
that `lucidosd_create()` gives (type `lucidosd_t *`).

### `int lucidosd_create(lucidosd_t **osd, uint32_t color, const char *font_name, double font_size)`

Creates an OSD and writes it to `*osd`. The OSD shows nothing until you call
`lucidosd_text()`.

- `color`: text colour as `0xRRGGBBAA`. For example, `0xFF0000FF` is red with
  full opacity and `0xFFFFFF80` is white with 50% opacity.
- `font_name`: font family, for example `"Monaco"` or `"DejaVu Sans"`. If the
  font is not installed, LucidOSD uses a monospace font.
- `font_size`: font size in logical pixels (points on macOS). LucidOSD scales
  it for HiDPI screens. It uses the display scale on macOS, Windows and
  Wayland, and the `Xft.dpi` setting on X11.

### `int lucidosd_destroy(lucidosd_t *osd)`

Removes the OSD from the screen and releases its resources. Do not use the
OSD after this call.

### `int lucidosd_text(lucidosd_t *osd, const char *message, lucidosd_position_t pos, int duration_ms)`

Shows `message` at `pos`. The message replaces the text that shows now. Use
`\n` to show more than one line.

- `message`: UTF-8 text.
- `pos`: one of the nine positions below.
- `duration_ms`: the time in milliseconds until LucidOSD removes the text. If
  the value is 0 or less, the text stays until the next `lucidosd_text()` or
  `lucidosd_destroy()` call.

### `int lucidosd_set_color(lucidosd_t *osd, uint32_t color)`

Changes the text colour (`0xRRGGBBAA`).

### `int lucidosd_set_font(lucidosd_t *osd, const char *font_name, double font_size)`

Changes the font and the font size. The parameters are the same as for
`lucidosd_create()`.

### `int lucidosd_set_offset(lucidosd_t *osd, int x, int y)`

Changes the distance in logical pixels between the text and the edges of the
work area. `x` is the distance from the left or the right edge. `y` is the
distance from the top or the bottom edge. A centred position does not use
the offset for that axis. The default is `LUCIDOSD_DEFAULT_OFFSET` (50) for
`x` and `y`.

If the OSD shows text, the `lucidosd_set_*()` functions draw it again
immediately. A display timeout continues to run.

### `int lucidosd_bar(lucidosd_t *osd, double value, lucidosd_position_t pos, int duration_ms)`

Not implemented. `lucidosd.h` declares this function, but no backend
contains it. If you call it, your program does not link.

### Positions

```c
OSD_TOP_LEFT     OSD_TOP_CENTER     OSD_TOP_RIGHT
OSD_MIDDLE_LEFT  OSD_MIDDLE_CENTER  OSD_MIDDLE_RIGHT
OSD_BOTTOM_LEFT  OSD_BOTTOM_CENTER  OSD_BOTTOM_RIGHT
```

LucidOSD puts the text in the work area of the primary monitor. The work area
does not include the menu bar, the Dock, the taskbar and the desktop panels.
On Wayland, the compositor selects the monitor.

### `int lucidosd_set_monitor(lucidosd_t *osd, int monitor)`

Selects the monitor: an index from 0 to `lucidosd_monitor_count(osd) - 1`,
`LUCIDOSD_MONITOR_PRIMARY` (the default) or `LUCIDOSD_MONITOR_POINTER` (the
monitor with the mouse pointer). The indexes go from left to right, then from
top to bottom. If the monitor is not there, LucidOSD uses the primary monitor.
On Wayland, the two special values let the compositor select the monitor.

### Return values

All functions return `0` on success, or a negative error code:

| Code | Meaning |
|---|---|
| `-1` | `osd` is `NULL` |
| `-2` | `font_name` or `message` is `NULL`, or an offset is less than 0 |
| `-3` | `font_size` is not more than 0, or `message` is not valid UTF-8 |
| `-4` | Cannot open the display, create the window, load the font or draw the text |
| `-5` | macOS only: see [Threads](#threads) |

### Threads

You can call all functions from all threads, for all OSDs. LucidOSD makes
the calls for an OSD occur one at a time.

macOS has these limits, because AppKit operates only on the main thread:

- `lucidosd_create()` and `lucidosd_destroy()` must run on the main thread.
  If you call them on a different thread, the application must run its event
  loop (`[NSApp run]`). If it does not, the functions return `-5`.
- If you call `lucidosd_text()` or a `lucidosd_set_*()` function on a
  different thread, LucidOSD sends the change to the main thread and returns
  immediately.
- When a display timeout expires, LucidOSD removes the text immediately, also
  when the main thread is busy.

## Test

```bash
make check                          # API tests on this machine (needs a display)
scripts/container.sh linux test     # Linux (X11) in a container, with Xvfb
scripts/container.sh wayland test   # Linux (Wayland) in a container, with headless sway
scripts/container.sh windows test   # Windows cross-build in a container, with Wine
scripts/test-all.sh                 # All of the above
```

The container scripts use podman or docker. They write logs and screenshots
to `build/<platform>/`.

`scripts/visual_test.py` examines the screen, in the containers and on the
Windows and macOS CI runners. It makes sure that:

- The text shows in all nine positions, without a background box.
- The text goes away when its display timeout expires.
- Two OSDs show at the same time.
- The `lucidosd_set_*()` functions change the text on the screen.

The GitHub Actions workflows run all the tests on Linux, Windows and macOS.

Wine cannot show per-pixel transparency. Thus, in the Windows container, a
black box shows behind the text. On real Windows, the box does not show.

## Not implemented

These XOSD functions are not in LucidOSD yet:

- Percentage and slider bars (`lucidosd_bar()`).
- Hide, show and "is on screen" functions.
- A function that waits until the text goes away.
- Shadow and outline.
- A scrolling display with more than one line position.
- A command-line tool, as `osd_cat`.

## Files

| Path | Contents |
|---|---|
| `lucidosd.h` | Public API |
| `lucidosd_cocoa.m` | macOS backend |
| `lucidosd_win32.c` | Windows backend |
| `lucidosd_linux.c` | Linux: selects the Wayland or the X11 backend, and runs the display timeout |
| `lucidosd_x11.c` | Linux X11 backend |
| `lucidosd_wayland.c` | Linux Wayland backend |
| `lucidosd_internal.h` | Code that all the backends use |
| `protocols/` | Wayland protocol definitions |
| `example.c` | Example program |
| `tests/` | API tests (`test_api.c`) and the visual test program (`osd_show.c`) |
| `scripts/` | Container tests and the visual tests |
| `.github/workflows/` | CI for Linux, Windows and macOS |

## License

Zero-Clause BSD. See `LICENSE`.
