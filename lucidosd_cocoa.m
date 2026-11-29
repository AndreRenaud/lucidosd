#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>

#import "lucidosd.h"

// Custom window class that cannot accept focus
@interface NonFocusableWindow : NSWindow
@end

@interface LucidOSDAppDelegate : NSObject <NSApplicationDelegate>
@property(strong) NonFocusableWindow *window;
@property(strong) NSView *contentView;
@property(strong) NSString *currentText;
@property(assign) double fontSize;
@property(strong) NSFont *monospaceFont;
@property(assign) CGFloat padding;

- (void)settext:(NSString *)newText;
- (void)settext:(NSString *)newText position:(lucidosd_position_t)pos;
- (NSPoint)calculateWindowOrigin:(lucidosd_position_t)pos
                     windowWidth:(CGFloat)windowWidth
                    windowHeight:(CGFloat)windowHeight;
- (void)createWindowWithColor:(NSColor *)backgroundColor alpha:(CGFloat)alpha;

@end

// Global instance of LucidOSDAppDelegate for C API access
static LucidOSDAppDelegate *g_appDelegate = nil;

@implementation NonFocusableWindow

- (BOOL)canBecomeKeyWindow
{
    return NO;
}

- (BOOL)canBecomeMainWindow
{
    return NO;
}

@end

@implementation LucidOSDAppDelegate

- (NSPoint)calculateWindowOrigin:(lucidosd_position_t)pos
                     windowWidth:(CGFloat)windowWidth
                    windowHeight:(CGFloat)windowHeight
{
    NSRect screenFrame = [[NSScreen mainScreen] visibleFrame];
    CGFloat margin = 50; // Margin from screen edges

    NSPoint origin;

    switch (pos) {
    case OSD_TOP_LEFT:
        origin.x = screenFrame.origin.x + margin;
        origin.y = screenFrame.origin.y + screenFrame.size.height -
                   windowHeight - margin;
        break;

    case OSD_TOP_CENTER:
        origin.x =
            screenFrame.origin.x + (screenFrame.size.width - windowWidth) / 2;
        origin.y = screenFrame.origin.y + screenFrame.size.height -
                   windowHeight - margin;
        break;

    case OSD_TOP_RIGHT:
        origin.x = screenFrame.origin.x + screenFrame.size.width -
                   windowWidth - margin;
        origin.y = screenFrame.origin.y + screenFrame.size.height -
                   windowHeight - margin;
        break;

    case OSD_MIDDLE_LEFT:
        origin.x = screenFrame.origin.x + margin;
        origin.y = screenFrame.origin.y +
                   (screenFrame.size.height - windowHeight) / 2;
        break;

    case OSD_MIDDLE_CENTER:
        origin.x =
            screenFrame.origin.x + (screenFrame.size.width - windowWidth) / 2;
        origin.y = screenFrame.origin.y +
                   (screenFrame.size.height - windowHeight) / 2;
        break;

    case OSD_MIDDLE_RIGHT:
        origin.x = screenFrame.origin.x + screenFrame.size.width -
                   windowWidth - margin;
        origin.y = screenFrame.origin.y +
                   (screenFrame.size.height - windowHeight) / 2;
        break;

    case OSD_BOTTOM_LEFT:
        origin.x = screenFrame.origin.x + margin;
        origin.y = screenFrame.origin.y + margin;
        break;

    case OSD_BOTTOM_CENTER:
        origin.x =
            screenFrame.origin.x + (screenFrame.size.width - windowWidth) / 2;
        origin.y = screenFrame.origin.y + margin;
        break;

    case OSD_BOTTOM_RIGHT:
        origin.x = screenFrame.origin.x + screenFrame.size.width -
                   windowWidth - margin;
        origin.y = screenFrame.origin.y + margin;
        break;

    default:
        // Default to center
        origin.x =
            screenFrame.origin.x + (screenFrame.size.width - windowWidth) / 2;
        origin.y = screenFrame.origin.y +
                   (screenFrame.size.height - windowHeight) / 2;
        break;
    }

    return origin;
}

- (void)settext:(NSString *)newText
{
    [self settext:newText position:OSD_MIDDLE_CENTER];
}

- (void)settext:(NSString *)newText position:(lucidosd_position_t)pos
{
    self.currentText = newText;

    // Calculate new text size
    NSDictionary *attributes = @{NSFontAttributeName : self.monospaceFont};
    NSSize textSize = [newText sizeWithAttributes:attributes];

    // Calculate new window size
    CGFloat windowWidth = textSize.width + (self.padding * 2);
    CGFloat windowHeight = textSize.height + (self.padding * 2);

    // Calculate window position based on position parameter
    NSPoint windowOrigin = [self calculateWindowOrigin:pos
                                           windowWidth:windowWidth
                                          windowHeight:windowHeight];

    // Resize and reposition the window
    NSRect newWindowRect =
        NSMakeRect(windowOrigin.x, windowOrigin.y, windowWidth, windowHeight);
    [self.window setFrame:newWindowRect display:YES];

    // Resize content view
    [self.contentView setFrame:NSMakeRect(0, 0, windowWidth, windowHeight)];

    // Create new text-shaped mask
    [self updateTextMask:newText
                withSize:textSize
             windowWidth:windowWidth
            windowHeight:windowHeight];
}

- (void)updateTextMask:(NSString *)text
              withSize:(NSSize)textSize
           windowWidth:(CGFloat)windowWidth
          windowHeight:(CGFloat)windowHeight
{
    // Create text-shaped mask using Core Text
    CAShapeLayer *textMask = [CAShapeLayer layer];

    // Create attributed string
    NSDictionary *attributes = @{NSFontAttributeName : self.monospaceFont};
    NSAttributedString *attributedString =
        [[NSAttributedString alloc] initWithString:text
                                        attributes:attributes];

    // Create text path
    CGMutablePathRef textPath = CGPathCreateMutable();
    CTFramesetterRef framesetter = CTFramesetterCreateWithAttributedString(
        (__bridge CFAttributedStringRef)attributedString);

    // Create a path for the text frame
    CGRect textRect = CGRectMake(self.padding, self.padding, textSize.width,
                                 textSize.height);
    CGPathRef framePath = CGPathCreateWithRect(textRect, NULL);
    CTFrameRef frame = CTFramesetterCreateFrame(
        framesetter, CFRangeMake(0, 0), framePath, NULL);

    CFArrayRef lines = CTFrameGetLines(frame);
    CGPoint lineOrigins[CFArrayGetCount(lines)];
    CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), lineOrigins);

    for (CFIndex i = 0; i < CFArrayGetCount(lines); i++) {
        CTLineRef line = CFArrayGetValueAtIndex(lines, i);
        CFArrayRef runs = CTLineGetGlyphRuns(line);

        for (CFIndex j = 0; j < CFArrayGetCount(runs); j++) {
            CTRunRef run = CFArrayGetValueAtIndex(runs, j);
            CTFontRef font = CFDictionaryGetValue(CTRunGetAttributes(run),
                                                  kCTFontAttributeName);

            CFIndex glyphCount = CTRunGetGlyphCount(run);
            CGGlyph glyphs[glyphCount];
            CGPoint positions[glyphCount];

            CTRunGetGlyphs(run, CFRangeMake(0, 0), glyphs);
            CTRunGetPositions(run, CFRangeMake(0, 0), positions);

            for (CFIndex k = 0; k < glyphCount; k++) {
                CGPathRef glyphPath =
                    CTFontCreatePathForGlyph(font, glyphs[k], NULL);
                if (glyphPath) {
                    // Adjust Y coordinate to account for padding and proper
                    // text positioning
                    CGFloat adjustedY = self.padding +
                                        (textSize.height - self.fontSize) +
                                        lineOrigins[i].y + positions[k].y;
                    CGPoint glyphPosition = CGPointMake(
                        lineOrigins[i].x + positions[k].x + self.padding,
                        adjustedY);
                    CGAffineTransform transform =
                        CGAffineTransformMakeTranslation(glyphPosition.x,
                                                         glyphPosition.y);
                    CGPathAddPath(textPath, &transform, glyphPath);
                    CGPathRelease(glyphPath);
                }
            }
        }
    }

    // Apply the new mask
    textMask.path = textPath;
    self.contentView.layer.mask = textMask;

    // Cleanup
    CGPathRelease(textPath);
    CGPathRelease(framePath);
    CFRelease(frame);
    CFRelease(framesetter);
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    // This method is called when the app finishes launching
    // All initialization is now handled through the C API lucidosd_init
    // function
}

- (void)createWindowWithColor:(NSColor *)backgroundColor alpha:(CGFloat)alpha
{
    // Create initial window with minimal size (will be resized by settext)
    NSRect windowRect = NSMakeRect(100, 100, 100, 100);
    NSUInteger windowStyle = NSWindowStyleMaskBorderless;

    self.window =
        [[NonFocusableWindow alloc] initWithContentRect:windowRect
                                              styleMask:windowStyle
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];

    // Make the window background transparent
    [self.window setBackgroundColor:[NSColor clearColor]];
    [self.window setOpaque:NO];
    [self.window setHasShadow:YES];
    [self.window setAlphaValue:alpha];

    // Make window non-focusable and click-through
    [self.window setLevel:NSFloatingWindowLevel];
    [self.window setIgnoresMouseEvents:YES];

    // Create a content view (will be resized by settext)
    self.contentView =
        [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
    [self.contentView setWantsLayer:YES];
    self.contentView.layer.backgroundColor = backgroundColor.CGColor;

    [self.window setContentView:self.contentView];
    [self.window setTitle:@"LucidOSD Window"];
    [self.window makeKeyAndOrderFront:nil];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app
{
    return YES;
}

@end

static int lucidosd_process_events(void)
{
    if (!g_appDelegate) {
        return -1; // AppDelegate not initialized
    }

    NSApplication *app = [NSApplication sharedApplication];

    // Ensure the app is launched
    [app finishLaunching];

    while (1) {
        // Process events immediately and return
        NSEvent *event = [app nextEventMatchingMask:NSEventMaskAny
                                          untilDate:[NSDate distantPast]
                                             inMode:NSDefaultRunLoopMode
                                            dequeue:YES];
        if (event) {
            [app sendEvent:event];
        } else {
            break; // No more events to process
        }
    }

    return 0; // Success
}

// C API Functions
int lucidosd_init(uint32_t color, const char *font_name, double font_size)
{
    // Check if already initialized
    if (g_appDelegate != nil) {
        return -1; // Already initialized
    }

    // Validate parameters
    if (!font_name) {
        return -2; // Invalid font name
    }

    if (font_size <= 0) {
        return -3; // Invalid font size
    }

    // Initialize NSApplication
    NSApplication *app = [NSApplication sharedApplication];
    [app setActivationPolicy:NSApplicationActivationPolicyRegular];

    // Create LucidOSDAppDelegate instance
    g_appDelegate = [[LucidOSDAppDelegate alloc] init];
    if (!g_appDelegate) {
        return -4; // Failed to create AppDelegate
    }

    // Set up base properties
    g_appDelegate.fontSize = font_size;
    g_appDelegate.padding = 20;
    // Set background color based on the color parameter
    // Convert uint32_t color (RGBA) to NSColor
    CGFloat red = ((color >> 24) & 0xFF) / 255.0;
    CGFloat green = ((color >> 16) & 0xFF) / 255.0;
    CGFloat blue = ((color >> 8) & 0xFF) / 255.0;
    CGFloat alpha = (color & 0xFF) / 255.0;

    // Set font
    NSString *fontNameString = [NSString stringWithUTF8String:font_name];
    g_appDelegate.monospaceFont = [NSFont fontWithName:fontNameString
                                                  size:font_size];
    if (!g_appDelegate.monospaceFont) {
        g_appDelegate.monospaceFont =
            [NSFont monospacedSystemFontOfSize:font_size
                                        weight:NSFontWeightRegular];
    }

    // Create window using helper method
    NSColor *backgroundColor = [NSColor colorWithRed:red
                                               green:green
                                                blue:blue
                                               alpha:1.0];
    [g_appDelegate createWindowWithColor:backgroundColor alpha:alpha];

    return 0; // Success
}

int lucidosd_text(const char *message, lucidosd_position_t pos,
                  int duration_ms)
{
    (void)duration_ms; // TODO: not yet implemented

    if (!g_appDelegate) {
        return -1; // AppDelegate not initialized
    }

    if (!message) {
        return -2; // Invalid message
    }

    // Convert C string to NSString
    NSString *nsMessage = [NSString stringWithUTF8String:message];
    if (!nsMessage) {
        return -3; // Failed to convert string
    }

    // Check if we're already on the main thread
    if ([NSThread isMainThread]) {
        // We're on the main thread, call settext directly
        [g_appDelegate settext:nsMessage position:pos];
    } else {
        // We're on a background thread, dispatch to main thread
        dispatch_sync(dispatch_get_main_queue(), ^{
          [g_appDelegate settext:nsMessage position:pos];
        });
    }

    lucidosd_process_events();

    return 0; // Success
}

int lucidosd_cleanup(void)
{
    if (!g_appDelegate) {
        return -1; // AppDelegate not initialized
    }

    // Hide and close the window
    if (g_appDelegate.window) {
        [g_appDelegate.window close];
        g_appDelegate.window = nil;
    }

    // Clear content view
    g_appDelegate.contentView = nil;

    // Clear other properties
    g_appDelegate.currentText = nil;
    g_appDelegate.monospaceFont = nil;

    // Release the AppDelegate instance
    g_appDelegate = nil;

    return 0; // Success
}
