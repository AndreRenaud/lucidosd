#include "lucidosd.h"
#include <stdio.h>
#include <unistd.h>

int main(void)
{
    // Semi-transparent red text, 56 pixels high
    lucidosd_t *volume = NULL;
    lucidosd_result_t result =
        lucidosd_create(&volume, 0xFF0000A0, "Monaco", 56.0);
    if (result != LUCIDOSD_OK) {
        printf("Failed to create the OSD: %d\n", result);
        return 1;
    }

    // A bar half full, with a speaker symbol (U+1F50A) as its label. It is
    // shown for 1 second, then removed automatically.
    lucidosd_bar(volume, "\xF0\x9F\x94\x8A", 0.5, OSD_TOP_CENTER, 1000);

    // A second OSD, shown at the same time as the first
    lucidosd_t *title = NULL;
    result = lucidosd_create(&title, 0xFFFFFFC0, "Helvetica", 32.0);
    if (result != LUCIDOSD_OK) {
        printf("Failed to create the second OSD: %d\n", result);
        lucidosd_destroy(volume);
        return 1;
    }
    // Text with a musical note symbol (U+266A)
    lucidosd_text(title, "\xE2\x99\xAA Now playing:\nSomething",
                  OSD_BOTTOM_LEFT, 0);
    sleep(2);

    // A bar with a text label, which stays until it is replaced
    lucidosd_bar(volume, "Volume", 0.8, OSD_TOP_CENTER, 0);

    // Change the appearance of text that is on the screen
    lucidosd_set_color(title, 0x00FF00FF);
    lucidosd_set_font(title, "Monaco", 72.0);
    lucidosd_set_offset(title, 100, 100);
    sleep(2);

    lucidosd_destroy(title);
    lucidosd_destroy(volume);
    return 0;
}
