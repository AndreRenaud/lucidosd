# LucidOSD

A modern, cross-platform library for creating on-screen display (OSD) text overlays, similar to traditional television displays. LucidOSD is the successor to XOSD, offering enhanced functionality and broader platform support.

## Features

- **Cross-Platform**: Runs on Windows, macOS, and Linux
- **Modern Architecture**: Clean, efficient codebase built from the ground up
- **Television-Style OSD**: Classic on-screen display text rendering
- **Lightweight**: Minimal resource usage and dependencies
- **Easy Integration**: Simple API for quick implementation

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

The screenshots are taken by the GitHub Actions workflows. Run
`scripts/screenshots.sh` to fetch them for the current (pushed) commit, or
`scripts/screenshots.sh --local` to capture them on this machine.

## Supported Platforms

- **Windows** - Native Win32 API support
- **macOS** - Cocoa framework integration
- **Linux** - X11, and native Wayland on compositors with the
  `wlr-layer-shell` protocol (sway, Hyprland, KDE and other wlroots-based
  compositors). Other Wayland compositors (e.g. GNOME) use X11 via XWayland.
  Set `LUCIDOSD_BACKEND=x11` or `LUCIDOSD_BACKEND=wayland` to force one.

## Quick Start

### Building

```bash
make            # macOS or Linux
./example
```

To cross-compile for Windows with mingw-w64:

```bash
make OS=Windows CC=x86_64-w64-mingw32-gcc
```

### Basic Usage

The library provides a simple C interface for displaying OSD text:

```c
#include "lucidosd.h"
#include <stdio.h>

int main() {
    // Initialize OSD with red color, Monaco font, size 56
    uint32_t red_color = 0xFF0000FF; // Red with full alpha (RGBA format)
    int result = lucidosd_init(red_color, "Monaco", 56.0);
    
    if (result != 0) {
        printf("Failed to initialize LucidOSD: %d\n", result);
        return 1;
    }
    
    // Display text at top center of screen
    result = lucidosd_text("Volume: 75%", OSD_TOP_CENTER, 0);
    if (result != 0) {
        printf("Failed to display text: %d\n", result);
        return 1;
    }
    
    // Text is automatically visible! No manual event processing needed.
    // Just sleep to keep it displayed for 3 seconds
    sleep(3);
    
    // Cleanup
    lucidosd_cleanup();
    return 0;
}
```

### Complete Example

Here's a more complete example showing proper event processing:

```c
#include "lucidosd.h"
#include <stdio.h>
#include <unistd.h>

int main() {
    // Initialize with semi-transparent green
    uint32_t green_color = 0x00FF00A0; // Green with transparency
    int result = lucidosd_init(green_color, "Monaco", 56.0);
    
    if (result != 0) {
        printf("Failed to initialize: %d\n", result);
        return 1;
    }
    
    // Display initial message
    lucidosd_text("System Starting...", OSD_TOP_CENTER, 0);
    sleep(2); // Show for 2 seconds - no manual event processing needed!
    
    // Update the message
    lucidosd_text("Ready!", OSD_TOP_CENTER, 0);
    sleep(1); // Show for 1 second
    
    // Clean up
    lucidosd_cleanup();
    return 0;
}
```

## Project Structure

- `lucidosd.h` - Public C API header
- `lucidosd_cocoa.m` - macOS Cocoa implementation
- `lucidosd_linux.c` - Linux front end: picks the Wayland or X11 backend
- `lucidosd_x11.c` - Linux X11 implementation
- `lucidosd_wayland.c` - Linux Wayland implementation (wlr-layer-shell)
- `protocols/` - Wayland protocol definitions
- `lucidosd_win32.c` - Windows Win32 implementation
- `lucidosd_internal.h` - Helpers shared between the implementations
- `example.c` - Example application demonstrating the API
- `tests/` - API tests (`test_api.c`) and a visual test driver (`osd_show.c`)
- `scripts/` - Container builds/tests and screenshot scripts (see Testing)
- `.github/workflows/` - CI for Linux, Windows and macOS
- `Makefile` - Build configuration
- `LICENSE` - Project license

## Building from Source

### Prerequisites

**macOS:**
- Xcode Command Line Tools
- Clang compiler

**Linux:**
- GCC or Clang
- X11, Xext (Shape), Xrandr, Xft and fontconfig development libraries
  (Debian/Ubuntu: `libx11-dev libxext-dev libxrandr-dev libxft-dev`)
- Wayland: `libwayland-dev` and `wayland-protocols` (FreeType comes with
  Xft). Build with `make WAYLAND=0` to leave Wayland support out.
- pkg-config

**Windows:**
- MinGW-w64 (native via MSYS2, or as a cross-compiler)

### Compilation

```bash
# Clone the repository
git clone <repository-url>
cd lucidosd

# Build
make

# Run example
./example
```

## Testing

```bash
make check                          # API tests on this machine (needs a display)
scripts/container.sh linux test     # Linux build + tests in a container (Xvfb)
scripts/container.sh wayland test   # ... against a headless Wayland compositor
scripts/container.sh windows test   # Windows cross-build + tests under Wine
scripts/test-all.sh                 # all of the above
```

The container scripts use podman (or docker) and write logs and screenshots
to `build/<platform>/`. On the Windows and macOS CI runners,
`scripts/visual_test.py` checks every position on a real desktop. Wine can't show per-pixel transparency, so the Windows
container draws a black box behind the text; the Windows GitHub Actions
workflow tests on a real Windows desktop instead.

## API Documentation

### Core Functions

#### `lucidosd_init(uint32_t color, const char *font_name, double font_size)`

Initializes the LucidOSD system with the specified appearance settings.

**Parameters:**
- `color`: Text color in RGBA format (e.g., `0xFF0000FF` for red with full alpha)
- `font_name`: Font name (e.g., "Monaco", "Helvetica")
- `font_size`: Font size in logical pixels (the same as points on macOS). It
  is scaled for HiDPI screens: by the display scale on macOS and Windows, and
  by the `Xft.dpi` setting on X11. If the font isn't installed, a monospace
  font is used instead.

**Returns:**
- `0` on success
- `-1` if already initialized
- `-2` if invalid font name
- `-3` if invalid font size
- `-4` if failed to create window
- `-5` (macOS only) if called off the main thread while the application isn't
  running its event loop

#### `lucidosd_text(const char *message, lucidosd_position_t pos, int duration_ms)`

Displays text on screen at the specified position with automatic event processing.

**Parameters:**
- `message`: Text to display
- `pos`: Screen position (see Position Constants below)
- `duration_ms`: Display duration in milliseconds (0 = display until changed)

**Returns:**
- `0` on success
- `-1` if not initialized
- `-2` if invalid message
- `-3` if failed to convert string

**Note:** This function automatically processes events to make the window visible. No manual event processing is typically required.

#### `lucidosd_process_events(double duration_seconds)`

Processes UI events to keep the OSD window visible and responsive.

**Parameters:**
- `duration_seconds`: How long to process events (0 = return immediately)

**Returns:**
- `0` on success
- `-1` if not initialized

**Note:** This function must be called regularly to keep the OSD visible.

#### `lucidosd_cleanup(void)`

Cleans up resources and closes the OSD window.

**Returns:**
- `0` on success
- `-1` if not initialized
- `-5` (macOS only) if called off the main thread while the application isn't
  running its event loop

### Important Notes

- **Automatic Event Processing**: `lucidosd_text()` automatically processes events to ensure the window is visible. Manual calls to `lucidosd_process_events()` are typically not needed.
- **Placement**: Positions are relative to the primary monitor's work area,
  which leaves out the menu bar, Dock, taskbar and desktop panels.
- **Thread Safety**: All functions may be called from any thread. On macOS,
  `lucidosd_init()` and `lucidosd_cleanup()` must run on the main thread: from
  another thread they only work while the application runs its event loop
  (`[NSApp run]`) and return `-5` otherwise. `lucidosd_text()` called from
  another thread on macOS queues the update for the main thread and returns
  immediately.
- **Resource Management**: Always call `lucidosd_cleanup()` before your application exits to properly release resources.
- **Simplified Usage**: Just call `lucidosd_text()` and use `sleep()` or other timing mechanisms to control display duration.

### Position Constants

```c
typedef enum {
    OSD_TOP_LEFT,
    OSD_TOP_CENTER,
    OSD_TOP_RIGHT,
    OSD_MIDDLE_LEFT,
    OSD_MIDDLE_CENTER,
    OSD_MIDDLE_RIGHT,
    OSD_BOTTOM_LEFT,
    OSD_BOTTOM_CENTER,
    OSD_BOTTOM_RIGHT
} lucidosd_position_t;
```

### Color Format

Colors are specified as 32-bit RGBA values:
- `0xFF0000FF` - Red with full alpha
- `0x00FF00FF` - Green with full alpha
- `0x0000FFFF` - Blue with full alpha
- `0xFFFFFF80` - White with 50% alpha

### Error Handling

All functions return integer error codes. Always check return values for proper error handling:

```c
int result = lucidosd_text("Hello", OSD_TOP_CENTER, 0);
if (result != 0) {
    printf("Error displaying text: %d\n", result);
    // Handle error appropriately
}
```

## Comparison with XOSD

LucidOSD improves upon XOSD with:

- Native support for modern operating systems
- Better Unicode and font handling
- Cleaner, more maintainable codebase
- Enhanced customization options
- Improved performance and memory usage

## Contributing

Contributions are welcome! Please feel free to submit pull requests, report bugs, or suggest features.

## License

See `LICENSE` file for details.

## Acknowledgments

- Thanks to the XOSD project for inspiration
- Built with modern cross-platform development practices

---

*LucidOSD - Clear, beautiful on-screen displays for the modern era*