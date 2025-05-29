#import <Cocoa/Cocoa.h>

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
- (void)createWindowWithColor:(NSColor *)backgroundColor alpha:(CGFloat)alpha;

@end
