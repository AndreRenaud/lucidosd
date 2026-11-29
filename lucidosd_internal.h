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

#endif
