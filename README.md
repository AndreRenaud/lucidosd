# LucidOSD

LucidOSD is a small C library that shows on-screen display (OSD) text above
all other windows. The text does not receive mouse clicks. It is similar to
XOSD, but also operates on macOS, Windows and Wayland.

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

On Linux, LucidOSD uses Wayland if the compositor supports `wlr-layer-shell`,
and X11 if not (for example, through XWayland on GNOME). To select a backend,
set `LUCIDOSD_BACKEND=x11` or `LUCIDOSD_BACKEND=wayland`.

## Build

### Prerequisites

- **macOS**: Xcode Command Line Tools.
- **Linux**: on Debian or Ubuntu:

  ```bash
  sudo apt install build-essential pkg-config libx11-dev libxext-dev \
      libxrandr-dev libxft-dev libwayland-dev wayland-protocols
  ```

  `make WAYLAND=0` builds without Wayland and its two packages.
- **Windows**: MinGW-w64, in MSYS2 or as a cross-compiler.

### Compile and install

```bash
make                                         # macOS or Linux
make OS=Windows CC=x86_64-w64-mingw32-gcc    # Windows, cross-compiled
make check                                   # API tests (needs a display)
sudo make install                            # Into /usr/local
```

`make` builds the static library `liblucidosd.a` and the `example` program.
`make install` installs the library, `lucidosd.h` and the pkg-config file
`lucidosd.pc`. To install into a different directory, set `PREFIX` (and
`DESTDIR` for packages). `make uninstall` removes the files.

### Link

After `make install`, use pkg-config:

```bash
cc app.c $(pkg-config --cflags --libs lucidosd)
```

Without pkg-config, or without `make install`, link the library and the
platform libraries:

```bash
# macOS
cc app.c -I. -L. -llucidosd -framework Cocoa -framework QuartzCore -framework CoreText

# Linux (with WAYLAND=0, remove wayland-client and freetype2)
cc app.c -I. -L. -llucidosd -pthread $(pkg-config --libs x11 xext xrandr \
    xrender xft fontconfig wayland-client freetype2)

# Windows
x86_64-w64-mingw32-gcc app.c -I. -L. -llucidosd -lgdi32 -luser32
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
    lucidosd_result_t ret = lucidosd_create(&osd, 0xFF0000FF, "Monaco", 56.0);
    if (ret != LUCIDOSD_OK) {
        fprintf(stderr, "lucidosd_create failed: %d\n", ret);
        return 1;
    }

    // Show the text for 2 seconds
    lucidosd_text(osd, "Volume 75%", OSD_TOP_CENTER, 2000);
    sleep(3);

    // Show a green bar, 80% full, with a speaker symbol as its label, until
    // the next change
    lucidosd_set_color(osd, 0x00FF00FF);
    lucidosd_bar(osd, "\xF0\x9F\x94\x8A", 0.8, OSD_TOP_CENTER, 0);
    sleep(3);

    lucidosd_destroy(osd);
    return 0;
}
```

The text shows immediately, without an event loop. Each OSD shows one text
or bar; create more OSDs to show more at the same time. Text is UTF-8, and
symbols such as ♪ and 🔊 show in the text colour if an installed font has
them. `lucidosd.h` describes all the functions, the return values and the
thread rules.

## Files

| Path | Contents |
|---|---|
| `lucidosd.h` | Public API |
| `lucidosd_cocoa.m`, `lucidosd_win32.c` | macOS and Windows backends |
| `lucidosd_linux.c` | Linux: selects the X11 or Wayland backend |
| `lucidosd_x11.c`, `lucidosd_wayland.c` | Linux backends |
| `tests/`, `scripts/` | API and visual tests, container scripts |

## License

Zero-Clause BSD. See `LICENSE`.
