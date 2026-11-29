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
    int ret = lucidosd_init(0xFF0000FF, "Monaco", 56.0);
    if (ret != 0) {
        fprintf(stderr, "lucidosd_init failed: %d\n", ret);
        return 1;
    }

    lucidosd_text("Volume 75%", OSD_TOP_CENTER, 0);
    sleep(3);

    lucidosd_text("Volume 80%", OSD_TOP_CENTER, 0);
    sleep(3);

    lucidosd_cleanup();
    return 0;
}
```

The text shows immediately. It stays on the screen until the next
`lucidosd_text()` call or `lucidosd_cleanup()`. You do not need an event
loop.

## API

### `int lucidosd_init(uint32_t color, const char *font_name, double font_size)`

Creates the OSD. Call it one time before the other functions.

- `color`: text colour as `0xRRGGBBAA`. For example, `0xFF0000FF` is red with
  full opacity and `0xFFFFFF80` is white with 50% opacity.
- `font_name`: font family, for example `"Monaco"` or `"DejaVu Sans"`. If the
  font is not installed, LucidOSD uses a monospace font.
- `font_size`: font size in logical pixels (points on macOS). LucidOSD scales
  it for HiDPI screens. It uses the display scale on macOS, Windows and
  Wayland, and the `Xft.dpi` setting on X11.

### `int lucidosd_text(const char *message, lucidosd_position_t pos, int duration_ms)`

Shows `message` at `pos`. The message replaces the text that shows now. Use
`\n` to show more than one line.

- `message`: UTF-8 text.
- `pos`: one of the nine positions below.
- `duration_ms`: not implemented. LucidOSD ignores this value.

### `int lucidosd_cleanup(void)`

Removes the OSD and releases its resources. After this call, you can call
`lucidosd_init()` again.

### `int lucidosd_bar(double value, lucidosd_position_t pos, int duration_ms)`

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
The text is 50 logical pixels from the edges of the work area. On Wayland,
the compositor selects the monitor.

### Return values

All functions return `0` on success, or a negative error code:

| Code | `lucidosd_init` | `lucidosd_text` | `lucidosd_cleanup` |
|---|---|---|---|
| `-1` | Already initialized | Not initialized | Not initialized |
| `-2` | `font_name` is `NULL` | `message` is `NULL` | |
| `-3` | `font_size` is not more than 0 | `message` is not valid UTF-8 | |
| `-4` | Cannot open the display or create the window | Windows and Wayland only: cannot draw the text | |
| `-5` | macOS only: see [Threads](#threads) | | macOS only: see [Threads](#threads) |

### Threads

You can call all functions from all threads. LucidOSD makes the calls occur
one at a time.

macOS has these limits, because AppKit operates only on the main thread:

- `lucidosd_init()` and `lucidosd_cleanup()` must run on the main thread. If
  you call them on a different thread, the application must run its event
  loop (`[NSApp run]`). If it does not, the functions return `-5`.
- If you call `lucidosd_text()` on a different thread, LucidOSD sends the
  change to the main thread and returns immediately.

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

The GitHub Actions workflows run the tests on Linux, Windows and macOS. On the
Windows and macOS runners, `scripts/visual_test.py` also examines the
screen. It makes sure that the text shows in all nine positions, without a
background box.

Wine cannot show per-pixel transparency. Thus, in the Windows container, a
black box shows behind the text. On real Windows, the box does not show.

## Not implemented

These XOSD functions are not in LucidOSD yet:

- Percentage and slider bars (`lucidosd_bar()`).
- A display timeout (`duration_ms`).
- Hide, show and "is on screen" functions.
- Shadow and outline.
- Changes to the offsets, colour or font after `lucidosd_init()`.
- More than one OSD at the same time.
- A command-line tool, as `osd_cat`.

## Files

| Path | Contents |
|---|---|
| `lucidosd.h` | Public API |
| `lucidosd_cocoa.m` | macOS backend |
| `lucidosd_win32.c` | Windows backend |
| `lucidosd_linux.c` | Linux: selects the Wayland or the X11 backend |
| `lucidosd_x11.c` | Linux X11 backend |
| `lucidosd_wayland.c` | Linux Wayland backend |
| `lucidosd_internal.h` | Code that all the backends use |
| `protocols/` | Wayland protocol definitions |
| `example.c` | Example program |
| `tests/` | API tests (`test_api.c`) and the visual test program (`osd_show.c`) |
| `scripts/` | Container tests |
| `.github/workflows/` | CI for Linux, Windows and macOS |

## License

Zero-Clause BSD. See `LICENSE`.
