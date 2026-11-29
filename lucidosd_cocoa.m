// macOS (Cocoa) backend for LucidOSD.
//
// The OSD is a borderless, click-through window at status-bar level that
// appears on every Space and over full-screen apps. Its content view is
// filled with the text colour and masked to the outline of the text.
//
// Threading: AppKit may only be used from the main thread.
// - lucidosd_text() may be called from any thread. On the main thread the
//   OSD is updated immediately; from another thread the update is queued to
//   the main thread and the call returns straight away (it never blocks, so
//   it can't deadlock against a busy main thread).
// - lucidosd_init() and lucidosd_cleanup() run on the main thread. From
//   another thread they are handed to the main thread when the application
//   is running its event loop ([NSApp run]); otherwise they return -5.
//
// When the host application doesn't run an event loop (e.g. a command line
// tool), LucidOSD processes pending events itself on each main-thread call.

#import <Cocoa/Cocoa.h>
#import <CoreText/CoreText.h>
#import <QuartzCore/QuartzCore.h>
#import <os/lock.h>

#import "lucidosd_internal.h"

#if !__has_feature(objc_arc)
#error "lucidosd_cocoa.m must be compiled with -fobjc-arc"
#endif

// Window that never takes keyboard focus
@interface LucidOSDWindow : NSWindow
@end

@implementation LucidOSDWindow

- (BOOL)canBecomeKeyWindow
{
    return NO;
}

- (BOOL)canBecomeMainWindow
{
    return NO;
}

@end

@interface LucidOSDController : NSObject
@property(strong) LucidOSDWindow *window;
@property(strong) NSView *contentView;
@property(strong) NSFont *font;

- (instancetype)initWithColor:(NSColor *)color
                        alpha:(CGFloat)alpha
                         font:(NSFont *)font;
- (void)showText:(NSString *)text position:(lucidosd_position_t)pos;
- (void)close;
@end

// The current OSD. Only modified on the main thread, but read from any
// thread, so access is guarded by g_lock.
static LucidOSDController *g_osd = nil;
static os_unfair_lock g_lock = OS_UNFAIR_LOCK_INIT;

static LucidOSDController *current_osd(void)
{
    os_unfair_lock_lock(&g_lock);
    LucidOSDController *osd = g_osd;
    os_unfair_lock_unlock(&g_lock);
    return osd;
}

static void set_current_osd(LucidOSDController *osd)
{
    os_unfair_lock_lock(&g_lock);
    g_osd = osd;
    os_unfair_lock_unlock(&g_lock);
}

@implementation LucidOSDController

- (instancetype)initWithColor:(NSColor *)color
                        alpha:(CGFloat)alpha
                         font:(NSFont *)font
{
    self = [super init];
    if (!self) {
        return nil;
    }
    self.font = font;

    self.window =
        [[LucidOSDWindow alloc] initWithContentRect:NSMakeRect(0, 0, 1, 1)
                                          styleMask:NSWindowStyleMaskBorderless
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    if (!self.window) {
        return nil;
    }
    self.window.releasedWhenClosed = NO;
    self.window.backgroundColor = [NSColor clearColor];
    self.window.opaque = NO;
    self.window.hasShadow = YES;
    self.window.alphaValue = alpha;
    self.window.ignoresMouseEvents = YES;

    // Above normal and floating windows, on every Space, and over
    // full-screen apps
    self.window.level = NSStatusWindowLevel;
    self.window.collectionBehavior =
        NSWindowCollectionBehaviorCanJoinAllSpaces |
        NSWindowCollectionBehaviorFullScreenAuxiliary |
        NSWindowCollectionBehaviorStationary |
        NSWindowCollectionBehaviorIgnoresCycle;

    self.contentView = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
    self.contentView.wantsLayer = YES;
    self.contentView.layer.backgroundColor = color.CGColor;
    self.window.contentView = self.contentView;

    return self;
}

// Builds a path containing the outlines of every glyph in frame
static CGPathRef create_glyph_path(CTFrameRef frame, CGPoint frame_origin)
{
    CGMutablePathRef path = CGPathCreateMutable();
    CFArrayRef lines = CTFrameGetLines(frame);
    CFIndex line_count = CFArrayGetCount(lines);
    if (line_count == 0) {
        return path;
    }

    CGPoint origins[line_count];
    CTFrameGetLineOrigins(frame, CFRangeMake(0, 0), origins);

    for (CFIndex i = 0; i < line_count; i++) {
        CTLineRef line = CFArrayGetValueAtIndex(lines, i);
        CFArrayRef runs = CTLineGetGlyphRuns(line);

        for (CFIndex j = 0; j < CFArrayGetCount(runs); j++) {
            CTRunRef run = CFArrayGetValueAtIndex(runs, j);
            CTFontRef font = CFDictionaryGetValue(CTRunGetAttributes(run),
                                                  kCTFontAttributeName);
            CFIndex glyph_count = CTRunGetGlyphCount(run);
            if (glyph_count == 0) {
                continue;
            }
            CGGlyph glyphs[glyph_count];
            CGPoint positions[glyph_count];
            CTRunGetGlyphs(run, CFRangeMake(0, 0), glyphs);
            CTRunGetPositions(run, CFRangeMake(0, 0), positions);

            for (CFIndex k = 0; k < glyph_count; k++) {
                CGPathRef glyph_path =
                    CTFontCreatePathForGlyph(font, glyphs[k], NULL);
                if (!glyph_path) {
                    continue;
                }
                // Line origins are relative to the frame's origin, and glyph
                // positions are relative to the line origin
                CGAffineTransform t = CGAffineTransformMakeTranslation(
                    frame_origin.x + origins[i].x + positions[k].x,
                    frame_origin.y + origins[i].y + positions[k].y);
                CGPathAddPath(path, &t, glyph_path);
                CGPathRelease(glyph_path);
            }
        }
    }
    return path;
}

- (void)showText:(NSString *)text position:(lucidosd_position_t)pos
{
    NSAttributedString *string = [[NSAttributedString alloc]
        initWithString:text
            attributes:@{NSFontAttributeName : self.font}];
    CTFramesetterRef framesetter = CTFramesetterCreateWithAttributedString(
        (__bridge CFAttributedStringRef)string);

    // Let Core Text size the (possibly multi-line) text
    CGSize text_size = CTFramesetterSuggestFrameSizeWithConstraints(
        framesetter, CFRangeMake(0, 0), NULL,
        CGSizeMake(CGFLOAT_MAX, CGFLOAT_MAX), NULL);
    CGFloat line_height =
        ceil(self.font.ascender - self.font.descender + self.font.leading);
    text_size.width = ceil(text_size.width);
    text_size.height = MAX(ceil(text_size.height), line_height);

    CGFloat pad = LUCIDOSD_PADDING;
    CGFloat win_w = text_size.width + pad * 2;
    CGFloat win_h = text_size.height + pad * 2;

    CGRect text_rect = CGRectMake(pad, pad, text_size.width, text_size.height);
    CGPathRef frame_path = CGPathCreateWithRect(text_rect, NULL);
    CTFrameRef frame = CTFramesetterCreateFrame(
        framesetter, CFRangeMake(0, 0), frame_path, NULL);
    CGPathRef glyph_path = create_glyph_path(frame, text_rect.origin);

    // Place the window on the primary screen (the one with the menu bar),
    // avoiding the menu bar and Dock. lucidosd_place works top-down, while
    // Cocoa's y axis points up.
    NSScreen *screen = [NSScreen screens].firstObject;
    NSRect area = screen ? screen.visibleFrame : NSMakeRect(0, 0, 1024, 768);
    int x, y_down;
    lucidosd_place(pos, 0, 0, (int)area.size.width, (int)area.size.height,
                   (int)win_w, (int)win_h, LUCIDOSD_MARGIN, &x, &y_down);
    NSRect win_rect =
        NSMakeRect(area.origin.x + x,
                   area.origin.y + area.size.height - y_down - win_h, win_w,
                   win_h);

    [self.window setFrame:win_rect display:NO];
    self.contentView.frame = NSMakeRect(0, 0, win_w, win_h);

    CAShapeLayer *mask = [CAShapeLayer layer];
    mask.path = glyph_path;
    self.contentView.layer.mask = mask;
    [self.window display];
    [self.window orderFrontRegardless];

    CGPathRelease(glyph_path);
    CFRelease(frame);
    CGPathRelease(frame_path);
    CFRelease(framesetter);
}

- (void)close
{
    [self.window orderOut:nil];
    [self.window close];
    self.window = nil;
    self.contentView = nil;
}

@end

// Handles pending events when the host application isn't running its own
// event loop, so that window changes are shown promptly. Main thread only.
static void process_events(void)
{
    NSApplication *app = [NSApplication sharedApplication];
    if (app.isRunning) {
        return; // The application's own event loop handles everything
    }
    for (;;) {
        NSEvent *event = [app nextEventMatchingMask:NSEventMaskAny
                                          untilDate:[NSDate distantPast]
                                             inMode:NSDefaultRunLoopMode
                                            dequeue:YES];
        if (!event) {
            break;
        }
        [app sendEvent:event];
    }
}

// Runs block on the main thread and waits for it. Returns NO (without
// running it) if that would deadlock because nothing is servicing the main
// thread's event loop.
static BOOL run_on_main_thread(dispatch_block_t block)
{
    if ([NSThread isMainThread]) {
        block();
        return YES;
    }
    if (![NSApplication sharedApplication].isRunning) {
        return NO;
    }
    dispatch_sync(dispatch_get_main_queue(), block);
    return YES;
}

static int init_on_main(uint32_t color, NSString *font_name, double font_size)
{
    if (current_osd()) {
        return -1; // Already initialized
    }

    NSApplication *app = [NSApplication sharedApplication];
    // A plain process (e.g. a command line tool) would otherwise get a Dock
    // icon; leave the policy of real applications alone.
    if (app.activationPolicy == NSApplicationActivationPolicyProhibited) {
        [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
    }
    static BOOL launched = NO;
    if (!app.isRunning && !launched) {
        [app finishLaunching];
        launched = YES;
    }

    NSFont *font = [NSFont fontWithName:font_name size:font_size];
    if (!font) {
        font = [NSFont monospacedSystemFontOfSize:font_size
                                           weight:NSFontWeightRegular];
    }

    NSColor *ns_color = [NSColor colorWithRed:((color >> 24) & 0xFF) / 255.0
                                        green:((color >> 16) & 0xFF) / 255.0
                                         blue:((color >> 8) & 0xFF) / 255.0
                                        alpha:1.0];
    LucidOSDController *osd =
        [[LucidOSDController alloc] initWithColor:ns_color
                                            alpha:(color & 0xFF) / 255.0
                                             font:font];
    if (!osd) {
        return -4; // Failed to create window
    }
    set_current_osd(osd);
    process_events();
    return 0;
}

int lucidosd_init(uint32_t color, const char *font_name, double font_size)
{
    if (current_osd()) {
        return -1; // Already initialized
    }
    if (!font_name) {
        return -2; // Invalid font name
    }
    if (font_size <= 0) {
        return -3; // Invalid font size
    }
    NSString *name = [NSString stringWithUTF8String:font_name];
    if (!name) {
        name = @"";
    }

    __block int ret;
    if (!run_on_main_thread(^{
          ret = init_on_main(color, name, font_size);
        })) {
        return -5; // Off the main thread with no event loop running
    }
    return ret;
}

int lucidosd_text(const char *message, lucidosd_position_t pos,
                  int duration_ms)
{
    (void)duration_ms; // TODO: not yet implemented

    LucidOSDController *osd = current_osd();
    if (!osd) {
        return -1; // Not initialized
    }
    if (!message) {
        return -2; // Invalid message
    }
    NSString *text = [NSString stringWithUTF8String:message];
    if (!text) {
        return -3; // Not valid UTF-8
    }

    if ([NSThread isMainThread]) {
        [osd showText:text position:pos];
        process_events();
    } else {
        dispatch_async(dispatch_get_main_queue(), ^{
          // Skip updates that arrive after cleanup (or re-init)
          if (current_osd() == osd) {
              [osd showText:text position:pos];
          }
        });
    }
    return 0;
}

int lucidosd_cleanup(void)
{
    __block int ret;
    if (!run_on_main_thread(^{
          LucidOSDController *osd = current_osd();
          if (!osd) {
              ret = -1; // Not initialized
              return;
          }
          set_current_osd(nil);
          [osd close];
          process_events();
          ret = 0;
        })) {
        return -5; // Off the main thread with no event loop running
    }
    return ret;
}
