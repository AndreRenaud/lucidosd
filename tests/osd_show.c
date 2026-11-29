// Visual test driver: shows text at each of the nine positions in turn so
// that an external script can take a screenshot of each one.
//
// For every position it prints "SHOWN <index> <name>" to stdout, then waits
// for a line on stdin before moving on. It prints "DONE" before exiting.
//
// Usage: osd_show [text] [color-hex-rgba] [font] [size]

#include "lucidosd.h"
#include <stdio.h>
#include <stdlib.h>

static const char *k_names[] = {
    "TOP_LEFT",    "TOP_CENTER",    "TOP_RIGHT",
    "MIDDLE_LEFT", "MIDDLE_CENTER", "MIDDLE_RIGHT",
    "BOTTOM_LEFT", "BOTTOM_CENTER", "BOTTOM_RIGHT",
};

int main(int argc, char *argv[])
{
    const char *text = argc > 1 ? argv[1] : "LucidOSD";
    uint32_t color =
        argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 16) : 0xFF0000FF;
    const char *font = argc > 3 ? argv[3] : "Monaco";
    double size = argc > 4 ? atof(argv[4]) : 48.0;

    int ret = lucidosd_init(color, font, size);
    if (ret != 0) {
        printf("ERROR init %d\n", ret);
        return 1;
    }

    char line[64];
    for (int pos = OSD_TOP_LEFT; pos <= OSD_BOTTOM_RIGHT; pos++) {
        ret = lucidosd_text(text, (lucidosd_position_t)pos, 0);
        if (ret != 0) {
            printf("ERROR text %d\n", ret);
            lucidosd_cleanup();
            return 1;
        }
        printf("SHOWN %d %s\n", pos, k_names[pos]);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) {
            break;
        }
    }

    lucidosd_cleanup();
    printf("DONE\n");
    fflush(stdout);
    return 0;
}
