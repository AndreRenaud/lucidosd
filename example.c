#include "lucidosd.h"
#include <stdio.h>
#include <unistd.h>

int main(void)
{
    // Semi-transparent red text, 56 pixels high
    lucidosd_t *volume = NULL;
    int result = lucidosd_create(&volume, 0xFF0000A0, "Monaco", 56.0);
    if (result != 0) {
        printf("Failed to create the OSD: %d\n", result);
        return 1;
    }

    // Shown for 2 seconds, then removed automatically
    lucidosd_text(volume, "Volume 50%", OSD_TOP_CENTER, 2000);
    sleep(3);

    // A second OSD, shown at the same time as the first
    lucidosd_t *title = NULL;
    result = lucidosd_create(&title, 0xFFFFFFC0, "Helvetica", 32.0);
    if (result != 0) {
        printf("Failed to create the second OSD: %d\n", result);
        lucidosd_destroy(volume);
        return 1;
    }
    lucidosd_text(volume, "Volume 80%", OSD_TOP_CENTER, 0);
    lucidosd_text(title, "Now playing:\nSomething", OSD_BOTTOM_LEFT, 0);
    sleep(2);

    // Change the appearance of text that is on the screen
    lucidosd_set_color(volume, 0x00FF00FF);
    lucidosd_set_font(volume, "Monaco", 72.0);
    lucidosd_set_offset(title, 100, 100);
    sleep(2);

    lucidosd_destroy(title);
    lucidosd_destroy(volume);
    return 0;
}
