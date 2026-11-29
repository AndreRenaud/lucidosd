#!/usr/bin/env python3
"""Visual tests for LucidOSD. Needs Pillow.

Usage: visual_test.py [--grab CMD] [--prefix CMD] [--box-ok]
                      <osd_show executable> <output directory>

On a real desktop (the Windows and macOS CI runners) screenshots come from
Pillow. In the containers, --grab gives a command that saves a screenshot to
the PNG file in its last argument, --prefix runs osd_show through e.g. wine,
and --box-ok accepts an opaque box behind the text (a Wine limitation).

Each test takes a screenshot before the OSD is shown, while it is shown and
after it has gone. Pixels that differ from both the before and after
screenshots belong to the OSD; anything that changed for another reason
(e.g. a clock) differs from only one of them. The tests check that:
  - at each of the nine positions, the OSD is in the expected ninth of the
    screen, and only the text is drawn: the changed pixels fill well under
    the area of their bounding box (an opaque box would fill all of it),
  - two lines of text are about twice as tall as one,
  - text with a duration goes away when it expires,
  - two OSDs show at the same time,
  - lucidosd_set_offset() moves the text, and
  - lucidosd_set_color() and lucidosd_set_font() change text that is shown,
  - lucidosd_bar() fills its bar in proportion, with the label on the left,
  - a symbol (U+1F50A, a speaker) is drawn, not the box for a missing glyph,
  - with one monitor, every lucidosd_set_monitor() choice uses it. (The
    containers test two monitors in run-tests.sh.)

System UI along the top and bottom edges (menu bar, Dock, taskbar) can
change while a test runs, so those bands are ignored; the OSD is always
placed inside the work area, clear of them.

Screenshots (and the masks of changed pixels) are saved to the output
directory. Exits non-zero on failure.
"""

import argparse
import os
import shlex
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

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
SETTLE = 1.0          # Seconds to wait before a screenshot

ARGS = None


def grab():
    if ARGS.grab:
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "grab.png")
            subprocess.run(shlex.split(ARGS.grab) + [path], check=True)
            return Image.open(path).convert("RGB")
    from PIL import ImageGrab
    # include_layered_windows: on Windows, capture layered (translucent)
    # windows such as the OSD; ignored elsewhere
    return ImageGrab.grab(include_layered_windows=True).convert("RGB")


def changed_mask(a, b):
    """1-bit mask of pixels whose largest channel difference is large,
    leaving out the system UI bands."""
    r, g, b_ = ImageChops.difference(a, b).split()
    biggest = ImageChops.lighter(ImageChops.lighter(r, g), b_)
    mask = biggest.point(lambda v: 255 if v > DIFF_THRESHOLD else 0, "1")
    width, height = mask.size
    blank = Image.new("1", (width, height), 0)
    top = int(height * IGNORE_TOP)
    bottom = int(height * (1 - IGNORE_BOTTOM))
    mask.paste(blank.crop((0, 0, width, top)), (0, 0))
    mask.paste(blank.crop((0, bottom, width, height)), (0, bottom))
    return mask


class Osd:
    """Runs osd_show for one position until close() is called."""

    def __init__(self, text, position, *options):
        command = shlex.split(ARGS.prefix) + [
            ARGS.exe, text, COLOR, FONT, SIZE, position, *options]
        self.proc = subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            text=True)
        line = ""
        self.monitors = 0
        while not line.startswith(("SHOWN", "ERROR")):
            line = self.proc.stdout.readline()
            if not line:
                break
            line = line.strip()
            if line.startswith("MONITORS"):
                self.monitors = int(line.split()[1])
        if not line.startswith("SHOWN"):
            self.proc.kill()
            raise RuntimeError(f"osd_show failed: {line!r}")

    def close(self):
        self.proc.stdin.write("\n")
        self.proc.stdin.flush()
        self.proc.wait(timeout=30)


MONITORS = 0  # lucidosd_monitor_count(), from the last Osd


def show(text, position, name, *options):
    """Shows the OSD and returns (mask of its pixels, screenshot)."""
    global MONITORS
    before = grab()
    osd = Osd(text, position, *options)
    MONITORS = osd.monitors
    time.sleep(SETTLE)
    during = grab()
    osd.close()
    time.sleep(SETTLE)
    after = grab()

    mask = ImageChops.logical_and(changed_mask(before, during),
                                  changed_mask(after, during))
    during.save(os.path.join(ARGS.out_dir, f"{name}.png"))
    mask.save(os.path.join(ARGS.out_dir, f"{name}-mask.png"))
    return mask, during


def count(mask):
    return mask.convert("L").histogram()[255]


def count_in(mask, box):
    return count(mask.crop(box))


def main():
    global ARGS
    parser = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0],
        formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--grab", help="screenshot command")
    parser.add_argument("--prefix", default="", help="run osd_show with")
    parser.add_argument("--box-ok", action="store_true",
                        help="accept an opaque box behind the text")
    parser.add_argument("exe")
    parser.add_argument("out_dir")
    ARGS = parser.parse_args()
    if not ARGS.prefix:
        ARGS.exe = os.path.abspath(ARGS.exe)
    os.makedirs(ARGS.out_dir, exist_ok=True)
    failures = 0

    def check(ok, message, todo=None):
        nonlocal failures
        if not ok and todo:
            print(f"ok - {message} # TODO {todo}", flush=True)
            return
        print(("ok - " if ok else "not ok - ") + message, flush=True)
        if not ok:
            failures += 1

    # --- The nine positions
    masks = {}
    for index, position in enumerate(POSITIONS):
        mask, shot = show("LucidOSD", position, f"{index}-{position}")
        masks[position] = mask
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
              f"its bounds)",
              todo="known Wine limitation" if ARGS.box_ok else None)

    # --- Multi-line layout: two lines should be about twice as tall as one
    single, _ = show("Line", "MIDDLE_CENTER", "single-line")
    double, _ = show("Line\nLine", "MIDDLE_CENTER", "two-lines")
    one, two = single.getbbox(), double.getbbox()
    if one and two:
        ratio = (two[3] - two[1]) / (one[3] - one[1])
        # An opaque box (Wine) adds the same padding to both
        low = 1.4 if ARGS.box_ok else 1.6
        check(low <= ratio <= 2.8,
              f"two lines are about twice as tall as one (x{ratio:.2f})")
    else:
        check(False, "multi-line text visible")

    # --- Display timeout: shown at first, gone when it expires, while
    # osd_show is still running
    before = grab()
    osd = Osd("LucidOSD", "MIDDLE_CENTER", "duration=2000")
    time.sleep(0.5)
    during = grab()
    time.sleep(3.5)
    expired = grab()
    osd.close()
    during.save(os.path.join(ARGS.out_dir, "timeout-shown.png"))
    expired.save(os.path.join(ARGS.out_dir, "timeout-expired.png"))
    shown_mask = changed_mask(before, during)
    box = shown_mask.getbbox()
    shown = count(shown_mask)
    left = count_in(changed_mask(before, expired), box) if box else 0
    check(shown >= MIN_PIXELS and left < MIN_PIXELS // 4,
          f"text goes away when its duration expires ({shown} pixels "
          f"shown, {left} left)")

    # --- Two OSDs at the same time
    mask, shot = show("Left", "MIDDLE_LEFT", "two-osds",
                      "second=MIDDLE_RIGHT:Right")
    width, height = shot.size
    left = count_in(mask, (0, 0, width // 3, height))
    right = count_in(mask, (width * 2 // 3, 0, width, height))
    check(left >= MIN_PIXELS and right >= MIN_PIXELS,
          f"two OSDs show at the same time ({left} and {right} pixels)")

    # --- Offsets: a 300 x 200 change moves the text in that proportion,
    # whatever the screen's scale
    near, _ = show("LucidOSD", "TOP_LEFT", "offset-near", "offset=100,100")
    far, _ = show("LucidOSD", "TOP_LEFT", "offset-far", "offset=400,300")
    a, b = near.getbbox(), far.getbbox()
    if a and b:
        dx, dy = b[0] - a[0], b[1] - a[1]
        check(dy > 0 and 1.2 <= dx / dy <= 1.8,
              f"lucidosd_set_offset moves the text (by {dx},{dy})")
    else:
        check(False, "lucidosd_set_offset: text visible")

    # --- Appearance changes on text that is shown: red to green, and twice
    # the size
    mask, shot = show("LucidOSD", "MIDDLE_CENTER", "appearance",
                      "recolor=00FF00FF", "resize=96")
    base, box = masks["MIDDLE_CENTER"].getbbox(), mask.getbbox()
    low = 1.4 if ARGS.box_ok else 1.6  # See the multi-line test
    red = green = 0
    if box:
        for (r, g, b_), m in zip(shot.crop(box).getdata(),
                                 mask.crop(box).getdata()):
            if m and max(r, g, b_) > 128:
                if g > r + 64 and g > b_ + 64:
                    green += 1
                elif r > g + 64 and r > b_ + 64:
                    red += 1
    check(green >= MIN_PIXELS and green > red * 5,
          f"lucidosd_set_color changes the text colour ({green} green, "
          f"{red} red pixels)")
    if base and box:
        ratio = (box[3] - box[1]) / (base[3] - base[1])
        check(low <= ratio <= 2.6,
              f"lucidosd_set_font changes the text size (x{ratio:.2f})")
    else:
        check(False, "lucidosd_set_font: text visible")

    # --- Bars: a half-full bar has about half of its middle row in the text
    # colour (the outline and the filled part). Red pixels, not the mask, so
    # that an opaque box (Wine) does not count.
    def red_run(shot, mask, box):
        row = (box[1] + box[3]) // 2
        return sum(1 for x in range(box[0], box[2])
                   if mask.getpixel((x, row)) and is_red(shot.getpixel((x, row))))

    def is_red(p):
        return p[0] > 128 and p[1] < 100 and p[2] < 100

    mask, shot = show("", "MIDDLE_CENTER", "bar-half", "bar=0.5")
    box = mask.getbbox()
    if box:
        ratio = red_run(shot, mask, box) / (box[2] - box[0])
        check(0.4 <= ratio <= 0.65 and box[2] - box[0] > 3 * (box[3] - box[1]),
              f"lucidosd_bar(0.5) fills half the bar ({ratio:.0%} of "
              f"{box[2] - box[0]}x{box[3] - box[1]})")
        bar_w = box[2] - box[0]
        mask, shot = show("Volume", "MIDDLE_CENTER", "bar-label", "bar=1")
        labelled = mask.getbbox()
        # The label adds width on the left of the bar, which is full
        check(labelled and labelled[2] - labelled[0] > bar_w * 1.2 and
              red_run(shot, mask, (labelled[2] - bar_w, labelled[1],
                                   labelled[2], labelled[3])) > bar_w * 0.8,
              f"lucidosd_bar shows the label on the left of the bar "
              f"({labelled and labelled[2] - labelled[0]} px wide, bar "
              f"{bar_w} px)")
    else:
        check(False, "lucidosd_bar: bar visible")

    # --- Symbols: a speaker draws differently from a character that no font
    # has (which draws a box)
    symbol, _ = show("\U0001F50A", "MIDDLE_CENTER", "symbol")
    missing, _ = show("\U0010FFFD", "MIDDLE_CENTER", "missing-glyph")
    differ = count(ImageChops.logical_xor(symbol, missing))
    biggest = max(count(symbol), count(missing))
    check(count(symbol) >= MIN_PIXELS and differ > biggest * 0.3,
          f"a speaker symbol is drawn ({count(symbol)} pixels, "
          f"{differ} differ from a missing glyph's {count(missing)})",
          todo="known Wine limitation" if ARGS.box_ok else None)

    # --- Monitor selection: with one monitor, the first, the pointer's and
    # one that isn't there are all the same as the primary monitor
    base = masks["TOP_LEFT"].getbbox()
    if MONITORS == 1 and base:
        for choice in ("0", "POINTER", "9"):
            mask, _ = show("LucidOSD", "TOP_LEFT", f"monitor-{choice}",
                           f"monitor={choice}")
            box = mask.getbbox()
            check(box and abs(box[0] - base[0]) <= 3 and
                  abs(box[1] - base[1]) <= 3,
                  f"monitor={choice} uses the only monitor (text at "
                  f"{box and box[:2]}, primary at {base[:2]})")
    else:
        check(MONITORS >= 1, f"lucidosd_monitor_count() is {MONITORS}")

    print(f"# {failures} failure(s)" if failures else "# all checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
