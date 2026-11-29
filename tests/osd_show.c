// Visual test driver: shows text at each of the nine positions in turn so
// that an external script can take a screenshot of each one.
//
// For every position it prints "SHOWN <index> <name>" to stdout, then waits
// for a line on stdin before moving on. It prints "DONE" before exiting.
// If a position (index or name, e.g. BOTTOM_LEFT) is given, only that
// position is shown. Before that it prints "MONITORS <count>".
//
// Usage: osd_show [text] [color-hex-rgba] [font] [size] [position]
// [option...]
//
// Options:
//   duration=MS        remove the text after MS milliseconds
//   offset=X,Y         lucidosd_set_offset(X, Y) before the text is shown
//   second=POS:TEXT    also show TEXT at POS with a second OSD
//   recolor=RRGGBBAA   lucidosd_set_color() after the text is shown
//   resize=SIZE        lucidosd_set_font() with SIZE after the text is shown
//   monitor=M          lucidosd_set_monitor(M) before the text is shown: an
//                      index, PRIMARY or POINTER
//   bar=VALUE          show a bar with the text as its label (none if empty)

#include "lucidosd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
// main()'s arguments use the ANSI code page: get them again as UTF-8
static char **utf8_args(int *argc)
{
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), argc);
    char **args = calloc((size_t)*argc + 1, sizeof(*args));
    for (int i = 0; wide && args && i < *argc; i++) {
        int len = WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, NULL, 0, 0, 0);
        args[i] = malloc((size_t)len);
        WideCharToMultiByte(CP_UTF8, 0, wide[i], -1, args[i], len, 0, 0);
    }
    return args;
}
#endif

static const char *k_names[] = {
    "TOP_LEFT",    "TOP_CENTER",    "TOP_RIGHT",
    "MIDDLE_LEFT", "MIDDLE_CENTER", "MIDDLE_RIGHT",
    "BOTTOM_LEFT", "BOTTOM_CENTER", "BOTTOM_RIGHT",
};

static int parse_position(const char *arg)
{
    for (int i = 0; i < 9; i++) {
        if (strcmp(arg, k_names[i]) == 0) {
            return i;
        }
    }
    char *end;
    long pos = strtol(arg, &end, 10);
    return (*end == '\0' && pos >= 0 && pos < 9) ? (int)pos : -1;
}

static int fail(const char *what, int ret, lucidosd_t *a, lucidosd_t *b)
{
    printf("ERROR %s %d\n", what, ret);
    if (b) {
        lucidosd_destroy(b);
    }
    if (a) {
        lucidosd_destroy(a);
    }
    return 1;
}

int main(int argc, char *argv[])
{
#ifdef _WIN32
    argv = utf8_args(&argc);
#endif
    const char *text = argc > 1 ? argv[1] : "LucidOSD";
    uint32_t color =
        argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 16) : 0xFF0000FF;
    const char *font = argc > 3 ? argv[3] : "Monaco";
    double size = argc > 4 ? atof(argv[4]) : 48.0;
    int first = OSD_TOP_LEFT, last = OSD_BOTTOM_RIGHT;
    if (argc > 5) {
        first = last = parse_position(argv[5]);
        if (first < 0) {
            printf("ERROR position %s\n", argv[5]);
            return 1;
        }
    }

    int duration = 0, offset_x = -1, offset_y = -1, second_pos = -1;
    const char *second_text = NULL;
    uint32_t recolor = 0;
    int recolor_set = 0;
    double resize = 0;
    int monitor = LUCIDOSD_MONITOR_PRIMARY;
    double bar = -1;
    for (int i = 6; i < argc; i++) {
        const char *arg = argv[i];
        if (strncmp(arg, "duration=", 9) == 0) {
            duration = atoi(arg + 9);
        } else if (strncmp(arg, "offset=", 7) == 0 &&
                   sscanf(arg + 7, "%d,%d", &offset_x, &offset_y) == 2) {
            // Parsed
        } else if (strncmp(arg, "second=", 7) == 0 && strchr(arg, ':')) {
            const char *colon = strchr(arg, ':');
            char name[32];
            snprintf(name, sizeof(name), "%.*s", (int)(colon - arg - 7),
                     arg + 7);
            second_pos = parse_position(name);
            second_text = colon + 1;
            if (second_pos < 0) {
                printf("ERROR position %s\n", name);
                return 1;
            }
        } else if (strncmp(arg, "recolor=", 8) == 0) {
            recolor = (uint32_t)strtoul(arg + 8, NULL, 16);
            recolor_set = 1;
        } else if (strncmp(arg, "resize=", 7) == 0) {
            resize = atof(arg + 7);
        } else if (strcmp(arg, "monitor=PRIMARY") == 0) {
            monitor = LUCIDOSD_MONITOR_PRIMARY;
        } else if (strcmp(arg, "monitor=POINTER") == 0) {
            monitor = LUCIDOSD_MONITOR_POINTER;
        } else if (strncmp(arg, "monitor=", 8) == 0) {
            monitor = atoi(arg + 8);
        } else if (strncmp(arg, "bar=", 4) == 0) {
            bar = atof(arg + 4);
        } else {
            printf("ERROR option %s\n", arg);
            return 1;
        }
    }

    lucidosd_t *osd = NULL, *second = NULL;
    int ret = lucidosd_create(&osd, color, font, size);
    if (ret != 0) {
        return fail("create", ret, NULL, NULL);
    }
    printf("MONITORS %d\n", lucidosd_monitor_count(osd));
    if ((ret = lucidosd_set_monitor(osd, monitor)) != 0) {
        return fail("monitor", ret, osd, NULL);
    }
    if (offset_x >= 0 &&
        (ret = lucidosd_set_offset(osd, offset_x, offset_y)) != 0) {
        return fail("offset", ret, osd, NULL);
    }
    if (second_text) {
        ret = lucidosd_create(&second, color, font, size);
        if (ret != 0) {
            return fail("create second", ret, osd, NULL);
        }
        ret = lucidosd_text(second, second_text,
                            (lucidosd_position_t)second_pos, duration);
        if (ret != 0) {
            return fail("text second", ret, osd, second);
        }
    }

    char line[64];
    for (int pos = first; pos <= last; pos++) {
        ret = bar >= 0 ? lucidosd_bar(osd, text[0] ? text : NULL, bar,
                                      (lucidosd_position_t)pos, duration)
                       : lucidosd_text(osd, text, (lucidosd_position_t)pos,
                                       duration);
        if (ret != 0) {
            return fail("text", ret, osd, second);
        }
        if (recolor_set && (ret = lucidosd_set_color(osd, recolor)) != 0) {
            return fail("recolor", ret, osd, second);
        }
        if (resize > 0 && (ret = lucidosd_set_font(osd, font, resize)) != 0) {
            return fail("resize", ret, osd, second);
        }
        printf("SHOWN %d %s\n", pos, k_names[pos]);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) {
            break;
        }
    }

    if (second) {
        lucidosd_destroy(second);
    }
    lucidosd_destroy(osd);
    printf("DONE\n");
    fflush(stdout);
    return 0;
}
