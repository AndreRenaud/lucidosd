// Writes a screenshot of the Composite overlay window to stdout as a PPM
// image. The overlay window is where compositing managers such as picom and
// xfwm4 draw the final screen image: capturing the root window (or using
// xwd) returns translucent windows' raw pixels without blending them.
// Used by common.sh; built inside the test container.
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/Xcomposite.h>
#include <stdio.h>

int main(void)
{
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) {
        fprintf(stderr, "capture_overlay: cannot open display\n");
        return 1;
    }
    Window root = DefaultRootWindow(dpy);
    Window overlay = XCompositeGetOverlayWindow(dpy, root);
    XWindowAttributes attrs;
    XGetWindowAttributes(dpy, overlay, &attrs);
    XImage *image = XGetImage(dpy, overlay, 0, 0, attrs.width, attrs.height,
                              AllPlanes, ZPixmap);
    if (!image) {
        fprintf(stderr, "capture_overlay: XGetImage failed\n");
        return 1;
    }

    printf("P6\n%d %d\n255\n", attrs.width, attrs.height);
    for (int y = 0; y < attrs.height; y++) {
        for (int x = 0; x < attrs.width; x++) {
            unsigned long pixel = XGetPixel(image, x, y);
            unsigned char rgb[3] = {
                (unsigned char)((pixel & image->red_mask) >> 16),
                (unsigned char)((pixel & image->green_mask) >> 8),
                (unsigned char)(pixel & image->blue_mask)};
            fwrite(rgb, 1, 3, stdout);
        }
    }

    XDestroyImage(image);
    XCompositeReleaseOverlayWindow(dpy, root);
    XCloseDisplay(dpy);
    return 0;
}
