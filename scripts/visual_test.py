#!/usr/bin/env python3
"""Visual tests for LucidOSD on a real desktop (the Windows and macOS CI
runners). Needs Pillow.

Usage: visual_test.py <osd_show executable> <output directory>

For each of the nine positions this takes a screenshot before the OSD is
shown, while it is shown and after it has gone. Pixels that differ from both
the before and after screenshots belong to the OSD; anything that changed
for another reason (e.g. a clock) differs from only one of them. It then
checks that:
  - the OSD is in the expected ninth of the screen, and
  - only the text was drawn: the changed pixels must fill well under the
    area of their bounding box (an opaque box would fill all of it).
Finally it checks that two lines of text are about twice as tall as one.

System UI along the top and bottom edges (menu bar, Dock, taskbar) can
change while a test runs, so those bands are ignored; the OSD is always
placed inside the work area, clear of them.

Screenshots (and the masks of changed pixels) are saved to the output
directory. Exits non-zero on failure.
"""

import os
import subprocess
import sys
import time

from PIL import Image, ImageChops, ImageGrab

POSITIONS = [
    "TOP_LEFT", "TOP_CENTER", "TOP_RIGHT",
    "MIDDLE_LEFT", "MIDDLE_CENTER", "MIDDLE_RIGHT",
    "BOTTOM_LEFT", "BOTTOM_CENTER", "BOTTOM_RIGHT",
]
COLOR = "FF0000FF"
FONT = "Monaco"
SIZE = "48"
DIFF_THRESHOLD = 40   # Per-channel difference that counts as "changed"
MIN_PIXELS = 200      # Fewer changed pixels than this: nothing was shown
MAX_FILL = 0.7        # Text fills well under this much of its bounding box
IGNORE_TOP = 0.05     # Fraction of the screen height to ignore at the top
IGNORE_BOTTOM = 0.10  # ... and at the bottom


def grab():
    # include_layered_windows: on Windows, capture layered (translucent)
    # windows such as the OSD; ignored elsewhere
    return ImageGrab.grab(include_layered_windows=True).convert("RGB")


def changed_mask(a, b):
    """1-bit mask of pixels whose largest channel difference is large."""
    r, g, b_ = ImageChops.difference(a, b).split()
    biggest = ImageChops.lighter(ImageChops.lighter(r, g), b_)
    return biggest.point(lambda v: 255 if v > DIFF_THRESHOLD else 0, "1")


def show(exe, text, position, out_dir, name):
    """Shows the OSD and returns (mask of its pixels, screenshot)."""
    before = grab()
    proc = subprocess.Popen(
        [exe, text, COLOR, FONT, SIZE, position],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    line = proc.stdout.readline().strip()
    if not line.startswith("SHOWN"):
        proc.kill()
        raise RuntimeError(f"osd_show failed: {line!r}")
    time.sleep(1)
    during = grab()
    proc.stdin.write("\n")
    proc.stdin.flush()
    proc.wait(timeout=15)
    time.sleep(1)
    after = grab()

    mask = ImageChops.logical_and(changed_mask(before, during),
                                  changed_mask(after, during))
    # Ignore the system UI bands (menu bar, Dock, taskbar)
    width, height = mask.size
    blank = Image.new("1", (width, height), 0)
    top = int(height * IGNORE_TOP)
    bottom = int(height * (1 - IGNORE_BOTTOM))
    mask.paste(blank.crop((0, 0, width, top)), (0, 0))
    mask.paste(blank.crop((0, bottom, width, height)), (0, bottom))

    during.save(os.path.join(out_dir, f"{name}.png"))
    mask.save(os.path.join(out_dir, f"{name}-mask.png"))
    return mask, during


def count(mask):
    return mask.convert("L").histogram()[255]


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    exe, out_dir = os.path.abspath(sys.argv[1]), sys.argv[2]
    os.makedirs(out_dir, exist_ok=True)
    failures = 0

    def check(ok, message):
        nonlocal failures
        print(("ok - " if ok else "not ok - ") + message, flush=True)
        if not ok:
            failures += 1

    for index, position in enumerate(POSITIONS):
        mask, shot = show(exe, "LucidOSD", position, out_dir,
                          f"{index}-{position}")
        pixels = count(mask)
        box = mask.getbbox()
        if pixels < MIN_PIXELS or not box:
            check(False, f"{position}: OSD visible ({pixels} pixels changed)")
            continue

        width, height = shot.size
        cx = (box[0] + box[2]) / 2
        cy = (box[1] + box[3]) / 2
        col, row = int(cx * 3 // width), int(cy * 3 // height)
        check((col, row) == (index % 3, index // 3),
              f"{position}: in expected region (centre {cx:.0f},{cy:.0f} "
              f"of {width}x{height})")

        fill = pixels / ((box[2] - box[0]) * (box[3] - box[1]))
        check(fill < MAX_FILL,
              f"{position}: only text drawn, no box (fills {fill:.0%} of "
              f"its bounds)")

    # Multi-line layout: two lines should be about twice as tall as one
    single, _ = show(exe, "Line", "MIDDLE_CENTER", out_dir, "single-line")
    double, _ = show(exe, "Line\nLine", "MIDDLE_CENTER", out_dir, "two-lines")
    one, two = single.getbbox(), double.getbbox()
    if one and two:
        ratio = (two[3] - two[1]) / (one[3] - one[1])
        check(1.6 <= ratio <= 2.8,
              f"two lines are about twice as tall as one (x{ratio:.2f})")
    else:
        check(False, "multi-line text visible")

    print(f"# {failures} failure(s)" if failures else "# all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
