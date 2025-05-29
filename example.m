#include "lucidosd.h"
#import <Cocoa/Cocoa.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, const char *argv[]) {
  @autoreleasepool {
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];

    // Initialize LucidOSD with green color, Monaco font, size 56
    uint32_t green_color = 0x00FF00FF; // Green with full alpha
    int result = lucidosd_init(green_color, "Monaco", 56.0);

    if (result != 0) {
      printf("Failed to initialize LucidOSD: %d\n", result);
      return 1;
    }

    printf("LucidOSD initialized successfully\n");

    // Display initial text
    result = lucidosd_text("Volume 50%", OSD_TOP_CENTER, 0);
    if (result != 0) {
      printf("Failed to display text: %d\n", result);
    } else {
      printf("Displaying 'Volume 50%%'...\n");
    }

    // Process events to show the window for 3 seconds
    lucidosd_process_events(3.0);

    result = lucidosd_text("NEW VALUE", OSD_TOP_CENTER, 0);
    if (result != 0) {
      printf("Failed to update text: %d\n", result);
    } else {
      printf("Text changed to 'NEW VALUE'...\n");
    }

    // Keep showing for 3 more seconds
    lucidosd_process_events(3.0);

    // Cleanup
    printf("Cleaning up...\n");
    result = lucidosd_cleanup();
    if (result != 0) {
      printf("Failed to cleanup: %d\n", result);
    } else {
      printf("LucidOSD cleaned up successfully\n");
    }
  }

  return 0;
}