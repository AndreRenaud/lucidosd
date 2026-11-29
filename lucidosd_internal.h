// Internal helpers shared between the platform backends. Not part of the
// public API.
#ifndef LUCIDOSD_INTERNAL_H
#define LUCIDOSD_INTERNAL_H

#include "lucidosd.h"

// Padding (in logical pixels) between the text and the edge of the OSD
// window. Backends that work in physical pixels scale it for HiDPI.
#define LUCIDOSD_PADDING 20

// lucidosd_place calculates the top-left corner of an OSD window of size
// win_w x win_h placed at pos within the screen area (area_x, area_y,
// area_w, area_h), margin_x pixels in from its left or right edge and
// margin_y pixels in from its top or bottom edge. Coordinates have their
// origin at the top-left, with y increasing downwards. Unknown positions
// fall back to OSD_MIDDLE_CENTER.
static inline void lucidosd_place(lucidosd_position_t pos, int area_x,
                                  int area_y, int area_w, int area_h,
                                  int win_w, int win_h, int margin_x,
                                  int margin_y, int *x, int *y)
{
    int p = (int)pos;
    if (p < (int)OSD_TOP_LEFT || p > (int)OSD_BOTTOM_RIGHT) {
        p = (int)OSD_MIDDLE_CENTER;
    }

    // The enum is laid out row-major: TOP_*, MIDDLE_*, BOTTOM_*
    int col = p % 3; // 0 = left, 1 = center, 2 = right
    int row = p / 3; // 0 = top, 1 = middle, 2 = bottom

    switch (col) {
    case 0:
        *x = area_x + margin_x;
        break;
    case 1:
        *x = area_x + (area_w - win_w) / 2;
        break;
    default:
        *x = area_x + area_w - win_w - margin_x;
        break;
    }

    switch (row) {
    case 0:
        *y = area_y + margin_y;
        break;
    case 1:
        *y = area_y + (area_h - win_h) / 2;
        break;
    default:
        *y = area_y + area_h - win_h - margin_y;
        break;
    }
}

// The bounds of a monitor, with the same axes as lucidosd_place
struct lucidosd_rect {
    int x, y, w, h;
};

// lucidosd_choose_monitor returns the array index of the monitor in
// monitors[0..count-1] that shows the OSD for monitor (see
// lucidosd_set_monitor). primary is the array index of the primary monitor,
// and pointer the pointer position (x, y), or NULL if it isn't known. If
// there is no such monitor, it returns primary.
static inline int
lucidosd_choose_monitor(const struct lucidosd_rect *monitors, int count,
                        int monitor, int primary, const int *pointer)
{
    if (monitor >= 0 && monitor < count) {
        // Indexes go from left to right, then from top to bottom
        for (int i = 0; i < count; i++) {
            const struct lucidosd_rect *a = &monitors[i];
            int rank = 0;
            for (int j = 0; j < count; j++) {
                const struct lucidosd_rect *b = &monitors[j];
                if (b->x < a->x ||
                    (b->x == a->x &&
                     (b->y < a->y || (b->y == a->y && j < i)))) {
                    rank++;
                }
            }
            if (rank == monitor) {
                return i;
            }
        }
    }
    if (monitor == LUCIDOSD_MONITOR_POINTER && pointer) {
        for (int i = 0; i < count; i++) {
            const struct lucidosd_rect *m = &monitors[i];
            if (pointer[0] >= m->x && pointer[0] < m->x + m->w &&
                pointer[1] >= m->y && pointer[1] < m->y + m->h) {
                return i;
            }
        }
    }
    return primary;
}

#endif
