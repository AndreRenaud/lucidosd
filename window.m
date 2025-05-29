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

  // Set a background color for the circular area
  contentView.layer.backgroundColor = [[NSColor greenColor] CGColor];

  // Add text label with monospace font BEFORE applying the mask
  NSTextField *textField =
      [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, size, size)];
  [textField setStringValue:@"Volume 50%"];
  [textField setBezeled:NO];
  [textField setDrawsBackground:NO];
  [textField setEditable:NO];
  [textField setSelectable:NO];
  [textField setAlignment:NSTextAlignmentCenter];
  [textField setTextColor:[NSColor whiteColor]];
  [textField setWantsLayer:YES]; // Ensure text field has a layer

  double fontSize = 56.0;

  // Set monospace font
  NSFont *monospaceFont = [NSFont fontWithName:@"Monaco" size:fontSize];
  if (!monospaceFont) {
    monospaceFont = [NSFont monospacedSystemFontOfSize:fontSize
                                                weight:NSFontWeightRegular];
  }
  [textField setFont:monospaceFont];

  // Center the text vertically - use a simpler approach
  [textField
      setFrame:NSMakeRect(50, (size / 2) - fontSize / 2, size - 100, fontSize)];

  [contentView addSubview:textField];

  // Apply circular mask AFTER adding the text
  contentView.layer.mask = [CAShapeLayer layer];
  ((CAShapeLayer *)contentView.layer.mask).path = [circlePath CGPath];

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