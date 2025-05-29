#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>

// Custom window class that cannot accept focus
@interface NonFocusableWindow : NSWindow
@end

@implementation NonFocusableWindow

- (BOOL)canBecomeKeyWindow {
  return NO;
}

- (BOOL)canBecomeMainWindow {
  return NO;
}

@end

@interface AppDelegate : NSObject <NSApplicationDelegate>
@property(strong) NonFocusableWindow *window;
@end

@implementation AppDelegate

- (void)applicationDidFinishLaunching:(NSNotification *)notification {
  // Set up text properties first to calculate window size
  NSString *text = @"Volume 50%";
  double fontSize = 56.0;

  // Set monospace font
  NSFont *monospaceFont = [NSFont fontWithName:@"Monaco" size:fontSize];
  if (!monospaceFont) {
    monospaceFont = [NSFont monospacedSystemFontOfSize:fontSize
                                                weight:NSFontWeightRegular];
  }

  // Calculate text size
  NSDictionary *attributes = @{NSFontAttributeName : monospaceFont};
  NSSize textSize = [text sizeWithAttributes:attributes];

  // Add padding around text
  CGFloat padding = 20;
  CGFloat windowWidth = textSize.width + (padding * 2);
  CGFloat windowHeight = textSize.height + (padding * 2);

  NSRect windowRect = NSMakeRect(100, 100, windowWidth, windowHeight);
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

  // Create a content view
  NSView *contentView = [[NSView alloc]
      initWithFrame:NSMakeRect(0, 0, windowWidth, windowHeight)];
  [contentView setWantsLayer:YES];

  // Set a background color - this will show through the text-shaped mask
  contentView.layer.backgroundColor = [[NSColor greenColor] CGColor];

  // Create text-shaped mask using Core Text
  CAShapeLayer *textMask = [CAShapeLayer layer];

  // Create attributed string
  NSAttributedString *attributedString =
      [[NSAttributedString alloc] initWithString:text attributes:attributes];

  // Create text path
  CGMutablePathRef textPath = CGPathCreateMutable();
  CTFramesetterRef framesetter = CTFramesetterCreateWithAttributedString(
      (__bridge CFAttributedStringRef)attributedString);

  // Create a path for the text frame
  CGRect textRect =
      CGRectMake(padding, padding, textSize.width, textSize.height);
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
          CGFloat adjustedY = padding + (textSize.height - fontSize) +
                              lineOrigins[i].y + positions[k].y;
          CGPoint glyphPosition = CGPointMake(
              lineOrigins[i].x + positions[k].x + padding, adjustedY);
          CGAffineTransform transform = CGAffineTransformMakeTranslation(
              glyphPosition.x, glyphPosition.y);
          CGPathAddPath(textPath, &transform, glyphPath);
          CGPathRelease(glyphPath);
        }
      }
    }
  }

  // No need for additional flipping since we handled it in the loop
  textMask.path = textPath;
  contentView.layer.mask = textMask;

  // Cleanup
  CGPathRelease(textPath);
  CGPathRelease(framePath);
  CFRelease(frame);
  CFRelease(framesetter);

  [self.window setContentView:contentView];
  [self.window setTitle:@"Circular Window"];
  [self.window makeKeyAndOrderFront:nil];
  [self.window center];
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app {
  return YES;
}

@end

int main(int argc, const char *argv[]) {
  @autoreleasepool {
    NSApplication *app = [NSApplication sharedApplication];

    AppDelegate *delegate = [[AppDelegate alloc] init];
    [app setDelegate:delegate];

    [app setActivationPolicy:NSApplicationActivationPolicyRegular];
    [app run];
  }

  return 0;
}