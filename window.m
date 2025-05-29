#import <Cocoa/Cocoa.h>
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
  // Create a square window for the circular shape
  CGFloat size = 400;
  NSRect windowRect = NSMakeRect(100, 100, size, size);
  NSUInteger windowStyle =
      NSWindowStyleMaskBorderless; // No title bar for clean circular look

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

  // Create a circular mask
  NSBezierPath *circlePath =
      [NSBezierPath bezierPathWithOvalInRect:NSMakeRect(0, 0, size, size)];

  // Create a custom content view with circular clipping
  NSView *contentView =
      [[NSView alloc] initWithFrame:NSMakeRect(0, 0, size, size)];
  [contentView setWantsLayer:YES];
  contentView.layer.mask = [CAShapeLayer layer];
  ((CAShapeLayer *)contentView.layer.mask).path = [circlePath CGPath];

  // Set a background color for the circular area
  contentView.layer.backgroundColor = [[NSColor windowBackgroundColor] CGColor];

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