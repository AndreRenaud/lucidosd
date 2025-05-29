#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>

#import "lucidosd.h"
#import "lucidosd_cocoa.h"

// Global instance of LucidOSDAppDelegate for C API access
static LucidOSDAppDelegate *g_appDelegate = nil;

@implementation NonFocusableWindow

- (BOOL)canBecomeKeyWindow {
  return NO;
}

- (BOOL)canBecomeMainWindow {
  return NO;
}

@end

@implementation LucidOSDAppDelegate

- (void)settext:(NSString *)newText {
  self.currentText = newText;

  // Calculate new text size
  NSDictionary *attributes = @{NSFontAttributeName : self.monospaceFont};
  NSSize textSize = [newText sizeWithAttributes:attributes];

  // Calculate new window size
  CGFloat windowWidth = textSize.width + (self.padding * 2);
  CGFloat windowHeight = textSize.height + (self.padding * 2);

  // Resize the window
  NSRect newWindowRect =
      NSMakeRect(self.window.frame.origin.x, self.window.frame.origin.y,
                 windowWidth, windowHeight);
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
          windowHeight:(CGFloat)windowHeight {
  // Create text-shaped mask using Core Text
  CAShapeLayer *textMask = [CAShapeLayer layer];

  // Create attributed string
  NSDictionary *attributes = @{NSFontAttributeName : self.monospaceFont};
  NSAttributedString *attributedString =
      [[NSAttributedString alloc] initWithString:text attributes:attributes];

  // Create text path
  CGMutablePathRef textPath = CGPathCreateMutable();
  CTFramesetterRef framesetter = CTFramesetterCreateWithAttributedString(
      (__bridge CFAttributedStringRef)attributedString);

  // Create a path for the text frame
  CGRect textRect =
      CGRectMake(self.padding, self.padding, textSize.width, textSize.height);
  CGPathRef framePath = CGPathCreateWithRect(textRect, NULL);
  CTFrameRef frame =
      CTFramesetterCreateFrame(framesetter, CFRangeMake(0, 0), framePath, NULL);

  CFArrayRef lines = CTFrameGetLines(frame);
  CGPoint lineOrigins[CFArrayGetCount(lines)];
  CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), lineOrigins);

  for (CFIndex i = 0; i < CFArrayGetCount(lines); i++) {
    CTLineRef line = CFArrayGetValueAtIndex(lines, i);
    CFArrayRef runs = CTLineGetGlyphRuns(line);

    for (CFIndex j = 0; j < CFArrayGetCount(runs); j++) {
      CTRunRef run = CFArrayGetValueAtIndex(runs, j);
      CTFontRef font =
          CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);

      CFIndex glyphCount = CTRunGetGlyphCount(run);
      CGGlyph glyphs[glyphCount];
      CGPoint positions[glyphCount];

      CTRunGetGlyphs(run, CFRangeMake(0, 0), glyphs);
      CTRunGetPositions(run, CFRangeMake(0, 0), positions);

      for (CFIndex k = 0; k < glyphCount; k++) {
        CGPathRef glyphPath = CTFontCreatePathForGlyph(font, glyphs[k], NULL);
        if (glyphPath) {
          // Adjust Y coordinate to account for padding and proper text
          // positioning
          CGFloat adjustedY = self.padding + (textSize.height - self.fontSize) +
                              lineOrigins[i].y + positions[k].y;
          CGPoint glyphPosition = CGPointMake(
              lineOrigins[i].x + positions[k].x + self.padding, adjustedY);
          CGAffineTransform transform = CGAffineTransformMakeTranslation(
              glyphPosition.x, glyphPosition.y);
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

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
  // Store global reference for C API access
  g_appDelegate = self;

  // Set up base properties
  self.fontSize = 56.0;
  self.padding = 20;

  // Set monospace font
  self.monospaceFont = [NSFont fontWithName:@"Monaco" size:self.fontSize];
  if (!self.monospaceFont) {
    self.monospaceFont =
        [NSFont monospacedSystemFontOfSize:self.fontSize
                                    weight:NSFontWeightRegular];
  }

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
  [self.window setAlphaValue:0.5]; // 50% transparency

  // Make window non-focusable and click-through
  [self.window setLevel:NSFloatingWindowLevel];
  [self.window setIgnoresMouseEvents:YES];

  // Create a content view (will be resized by settext)
  self.contentView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
  [self.contentView setWantsLayer:YES];

  // Set a background color - this will show through the text-shaped mask
  self.contentView.layer.backgroundColor = [[NSColor greenColor] CGColor];

  [self.window setContentView:self.contentView];
  [self.window setTitle:@"LucidOSD Window"];
  [self.window makeKeyAndOrderFront:nil];
  [self.window center];

  // Set initial text using settext function
  [self settext:@"Volume 50%"];

  // Schedule text change after 1 second
  [self performSelector:@selector(changeTextAfterDelay)
             withObject:nil
             afterDelay:1.0];
}

- (void)changeTextAfterDelay {
  [self settext:@"NEW VALUE"];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {
  return YES;
}

@end

// C API Functions
int lucidosd_init(uint32_t color, const char *font_name, double font_size) {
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

  // Create initial window with minimal size (will be resized by settext)
  NSRect windowRect = NSMakeRect(100, 100, 100, 100);
  NSUInteger windowStyle = NSWindowStyleMaskBorderless;

  g_appDelegate.window =
      [[NonFocusableWindow alloc] initWithContentRect:windowRect
                                            styleMask:windowStyle
                                              backing:NSBackingStoreBuffered
                                                defer:NO];

  // Make the window background transparent
  [g_appDelegate.window setBackgroundColor:[NSColor clearColor]];
  [g_appDelegate.window setOpaque:NO];
  [g_appDelegate.window setHasShadow:YES];
  [g_appDelegate.window setAlphaValue:alpha];

  // Make window non-focusable and click-through
  [g_appDelegate.window setLevel:NSFloatingWindowLevel];
  [g_appDelegate.window setIgnoresMouseEvents:YES];

  // Create a content view (will be resized by settext)
  g_appDelegate.contentView =
      [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
  [g_appDelegate.contentView setWantsLayer:YES];

  NSColor *backgroundColor = [NSColor colorWithRed:red
                                             green:green
                                              blue:blue
                                             alpha:1.0];
  g_appDelegate.contentView.layer.backgroundColor = backgroundColor.CGColor;

  [g_appDelegate.window setContentView:g_appDelegate.contentView];
  [g_appDelegate.window setTitle:@"LucidOSD Window"];
  [g_appDelegate.window makeKeyAndOrderFront:nil];
  [g_appDelegate.window center];

  return 0; // Success
}

int lucidosd_text(const char *message, lucidosd_position_t pos,
                  int duration_ms) {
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

  // Call settext on the main thread
  dispatch_async(dispatch_get_main_queue(), ^{
    [g_appDelegate settext:nsMessage];
  });

  return 0; // Success
}

int lucidosd_cleanup(void) {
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

int lucidosd_process_events(double duration_seconds) {
  if (!g_appDelegate) {
    return -1; // AppDelegate not initialized
  }

  NSApplication *app = [NSApplication sharedApplication];

  // Ensure the app is launched
  [app finishLaunching];

  if (duration_seconds <= 0) {
    // Process events immediately and return
    NSEvent *event = [app nextEventMatchingMask:NSEventMaskAny
                                      untilDate:[NSDate distantPast]
                                         inMode:NSDefaultRunLoopMode
                                        dequeue:YES];
    if (event) {
      [app sendEvent:event];
    }
    return 0;
  }

  // Process events for the specified duration
  NSDate *endTime = [NSDate dateWithTimeIntervalSinceNow:duration_seconds];
  while ([endTime timeIntervalSinceNow] > 0) {
    NSEvent *event =
        [app nextEventMatchingMask:NSEventMaskAny
                         untilDate:[NSDate dateWithTimeIntervalSinceNow:0.1]
                            inMode:NSDefaultRunLoopMode
                           dequeue:YES];
    if (event) {
      [app sendEvent:event];
    }
  }

  return 0; // Success
}
