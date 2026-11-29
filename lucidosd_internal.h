// Internal helpers shared between the backends. Not part of the public API.
#ifndef LUCIDOSD_INTERNAL_H
#define LUCIDOSD_INTERNAL_H

#include <string.h>

#include "lucidosd.h"

// Padding (in logical pixels) between the text and the edge of the OSD
// window. Backends that work in physical pixels scale it for HiDPI.
#define LUCIDOSD_PADDING 20

// The most monitors a backend looks at
#define LUCIDOSD_MAX_MONITORS 32

// A rectangle, with the origin at the top-left and y increasing downwards
struct lucidosd_rect {
    int x, y, w, h;
};

// The column (0 = left, 1 = centre, 2 = right) and row (0 = top, 1 =
// middle, 2 = bottom) of pos. Unknown positions are the centre.
static inline void lucidosd_grid(lucidosd_position_t pos, int *col, int *row)
{
    int p = pos >= OSD_TOP_LEFT && pos <= OSD_BOTTOM_RIGHT
                ? (int)pos
                : (int)OSD_MIDDLE_CENTER;
    *col = p % 3;
    *row = p / 3;
}

// One coordinate of a window of length win in an area: margin in from its
// start (index 0), centred (1) or margin in from its end (2)
static inline int lucidosd_align(int index, int start, int length, int win,
                                 int margin)
{
    return index == 0   ? start + margin
           : index == 1 ? start + (length - win) / 2
                        : start + length - win - margin;
}

// lucidosd_place calculates the top-left corner (*x, *y) of a win_w x win_h
// window at pos in area, margin_x in from its left or right edge and
// margin_y in from its top or bottom edge
static inline void lucidosd_place(lucidosd_position_t pos,
                                  struct lucidosd_rect area, int win_w,
                                  int win_h, int margin_x, int margin_y,
                                  int *x, int *y)
{
    int col, row;
    lucidosd_grid(pos, &col, &row);
    *x = lucidosd_align(col, area.x, area.w, win_w, margin_x);
    *y = lucidosd_align(row, area.y, area.h, win_h, margin_y);
}

// The value for "no bar" (lucidosd_text) in the backends; bars are 0 to 1
#define LUCIDOSD_NO_BAR (-1.0)

// Clamps a bar value to 0..1 (NaN is 0)
static inline double lucidosd_bar_value(double value)
{
    return value > 0 ? (value < 1 ? value : 1) : 0;
}

// Places a bar after a label of text_w x text_h, whose top-left corner is at
// (pad, pad) and whose lines are line_h high. Sets *bar to the bar's bounds
// and returns the width of the label and bar together.
static inline int lucidosd_bar_place(int text_w, int text_h, int line_h,
                                     int pad, struct lucidosd_rect *bar)
{
    int gap = text_w ? line_h / 2 : 0;
    bar->w = line_h * 8;
    bar->h = line_h / 2 > 4 ? line_h / 2 : 4;
    bar->x = pad + text_w + gap;
    bar->y = pad + (text_h - bar->h) / 2;
    return text_w + gap + bar->w;
}

// The rectangles that make a bar (value 0 to 1) with these bounds: four for
// the outline, then the filled part, with a gap between them. None overlap.
// Returns the number of rectangles (4 or 5).
static inline int lucidosd_bar_rects(double value, struct lucidosd_rect bar,
                                     struct lucidosd_rect rects[5])
{
    int b = bar.h / 8 > 1 ? bar.h / 8 : 1; // Line width
    rects[0] = (struct lucidosd_rect){bar.x, bar.y, bar.w, b};
    rects[1] = (struct lucidosd_rect){bar.x, bar.y + bar.h - b, bar.w, b};
    rects[2] = (struct lucidosd_rect){bar.x, bar.y + b, b, bar.h - 2 * b};
    rects[3] = (struct lucidosd_rect){bar.x + bar.w - b, bar.y + b, b,
                                      bar.h - 2 * b};
    rects[4] = (struct lucidosd_rect){bar.x + 2 * b, bar.y + 2 * b,
                                      (int)((bar.w - 4 * b) * value + 0.5),
                                      bar.h - 4 * b};
    return rects[4].w > 0 && rects[4].h > 0 ? 5 : 4;
}

// Returns the length of the first line of text, and sets *next to the line
// after it, or NULL if there are no more lines. Use as:
//   for (const char *line = text, *next; line; line = next) {
//       int len = lucidosd_line(line, &next);
static inline int lucidosd_line(const char *text, const char **next)
{
    const char *nl = strchr(text, '\n');
    *next = nl ? nl + 1 : NULL;
    return nl ? (int)(nl - text) : (int)strlen(text);
}

// Argument checks for the public functions: return LUCIDOSD_OK or the error
static inline lucidosd_result_t lucidosd_check(const void *osd, int invalid)
{
    return !osd      ? LUCIDOSD_ERROR_NULL_OSD
           : invalid ? LUCIDOSD_ERROR_INVALID_ARGUMENT
                     : LUCIDOSD_OK;
}

static inline lucidosd_result_t
lucidosd_check_font(const void *osd, const char *font_name, double font_size)
{
    return lucidosd_check(osd, !font_name || !(font_size > 0));
}

// lucidosd_choose_monitor returns the array index of the monitor in
// monitors[0..count-1] that shows the OSD for monitor (see
// lucidosd_set_monitor). primary is the array index of the primary monitor,
// and pointer the pointer position (x, y), or NULL if it isn't known. If
// there is no such monitor, it returns primary.
static inline int
lucidosd_choose_monitor(const struct lucidosd_rect *monitors, int count,
                        int monitor, int primary, const int *pointer)
{
    for (int i = 0; i < count; i++) {
        const struct lucidosd_rect *a = &monitors[i];
        if (monitor >= 0) {
            // Indexes go from left to right, then from top to bottom
            int rank = 0;
            for (int j = 0; j < count; j++) {
                const struct lucidosd_rect *b = &monitors[j];
                rank +=
                    b->x < a->x || (b->x == a->x &&
                                    (b->y < a->y || (b->y == a->y && j < i)));
            }
            if (rank == monitor) {
                return i;
            }
        } else if (monitor == LUCIDOSD_MONITOR_POINTER && pointer &&
                   pointer[0] >= a->x && pointer[0] < a->x + a->w &&
                   pointer[1] >= a->y && pointer[1] < a->y + a->h) {
            return i;
        }
    }
    return primary;
}

#endif
