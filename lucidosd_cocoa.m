// macOS (Cocoa) backend for LucidOSD.
//
// Each OSD is a borderless, click-through window at status-bar level that
// appears on every Space and over full-screen apps. A layer in its content
// view is filled with the text colour and masked with the text, which Core
// Text draws into an alpha-only bitmap.
//
// Threading: AppKit may only be used from the main thread.
// - lucidosd_text() and the lucidosd_set_*() functions may be called from
//   any thread. On the main thread the OSD is updated immediately; from
//   another thread the update is queued to the main thread and the call
//   returns straight away (it never blocks, so it can't deadlock against a
//   busy main thread).
// - lucidosd_create() and lucidosd_destroy() run on the main thread. From
//   another thread they are handed to the main thread when the application
//   is running its event loop ([NSApp run]); otherwise they return
//   LUCIDOSD_ERROR_NOT_MAIN_THREAD.
//
// When the host application doesn't run an event loop (e.g. a command line
// tool), LucidOSD processes pending events itself on each main-thread call.
//
// The display timeout runs on a background queue. When it expires it hides
// the text layer with Core Animation (which may be used from any thread), so
// the text goes away on time even if the main thread is busy or asleep. The
// window itself is ordered out the next time the main thread runs.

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
@property(strong) CALayer *textLayer;
@property(strong) NSFont *font;
@property(assign) int offsetX;
@property(assign) int offsetY;
@property(assign) int monitor;
@property(copy) NSString *text;
@property(assign) double bar; // LUCIDOSD_NO_BAR, or 0 to 1
@property(assign) lucidosd_position_t pos;
@end

@implementation LucidOSDController {
    // Guard the state the timeout's background queue uses
    os_unfair_lock _lock;
    uint64_t _generation; // Changes whenever new text is shown
    BOOL _visible;
    BOOL _closed;
}

- (instancetype)initWithFont:(NSFont *)font
{
    self = [super init];
    if (!self) {
        return nil;
    }
    _lock = OS_UNFAIR_LOCK_INIT;
    self.font = font;
    self.offsetX = self.offsetY = LUCIDOSD_DEFAULT_OFFSET;
    self.monitor = LUCIDOSD_MONITOR_PRIMARY;

    self.window = [[LucidOSDWindow alloc]
        initWithContentRect:NSMakeRect(0, 0, 1, 1)
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];
    if (!self.window) {
        return nil;
    }
    self.window.releasedWhenClosed = NO;
    self.window.backgroundColor = [NSColor clearColor];
    self.window.opaque = NO;
    // No shadow: the window server keeps it after the timeout hides the
    // text layer (and the other backends don't draw one)
    self.window.hasShadow = NO;
    self.window.ignoresMouseEvents = YES;

    // Above normal and floating windows, on every Space, and over
    // full-screen apps
    self.window.level = NSStatusWindowLevel;
    self.window.collectionBehavior =
        NSWindowCollectionBehaviorCanJoinAllSpaces |
        NSWindowCollectionBehaviorFullScreenAuxiliary |
        NSWindowCollectionBehaviorStationary |
        NSWindowCollectionBehaviorIgnoresCycle;

    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 1, 1)];
    view.wantsLayer = YES;
    self.window.contentView = view;

    // A layer of our own (not the view's), so the timeout may change it from
    // a background thread
    self.textLayer = [CALayer layer];
    self.textLayer.actions = @{@"hidden" : [NSNull null]};
    [view.layer addSublayer:self.textLayer];

    return self;
}

- (void)setColor:(uint32_t)color
{
    CGFloat alpha = (color & 0xFF) / 255.0;
    NSColor *ns_color = [NSColor colorWithRed:((color >> 24) & 0xFF) / 255.0
                                        green:((color >> 16) & 0xFF) / 255.0
                                         blue:((color >> 8) & 0xFF) / 255.0
                                        alpha:1.0];
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    self.textLayer.backgroundColor = ns_color.CGColor;
    [CATransaction commit];
    self.window.alphaValue = alpha;
}

// The screen that shows the OSD (see lucidosd_set_monitor). The primary
// screen is the first one, with the menu bar. Main thread only.
static NSScreen *choose_screen(int monitor)
{
    NSArray<NSScreen *> *screens = [NSScreen screens];
    struct lucidosd_rect rects[LUCIDOSD_MAX_MONITORS];
    int count = (int)MIN(screens.count, (NSUInteger)LUCIDOSD_MAX_MONITORS);
    if (count == 0) {
        return nil;
    }
    // Core Graphics bounds have a top-left origin, like lucidosd_place
    for (int i = 0; i < count; i++) {
        NSNumber *number = screens[i].deviceDescription[@"NSScreenNumber"];
        CGRect b = CGDisplayBounds(number.unsignedIntValue);
        rects[i] =
            (struct lucidosd_rect){(int)b.origin.x, (int)b.origin.y,
                                   (int)b.size.width, (int)b.size.height};
    }
    int pointer[2], *have_pointer = NULL;
    if (monitor == LUCIDOSD_MONITOR_POINTER) {
        CGEventRef event = CGEventCreate(NULL);
        if (event) {
            CGPoint p = CGEventGetLocation(event);
            CFRelease(event);
            pointer[0] = (int)floor(p.x);
            pointer[1] = (int)floor(p.y);
            have_pointer = pointer;
        }
    }
    return screens[lucidosd_choose_monitor(rects, count, monitor, 0,
                                           have_pointer)];
}

// Lays out and shows text. Main thread only.
- (void)render
{
    NSAttributedString *string = [[NSAttributedString alloc]
        initWithString:self.text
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

    int pad = LUCIDOSD_PADDING;
    struct lucidosd_rect bar_rect;
    CGFloat content_w =
        self.bar >= 0
            ? lucidosd_bar_place((int)text_size.width, (int)text_size.height,
                                 (int)line_height, pad, &bar_rect)
            : text_size.width;
    CGFloat win_w = content_w + pad * 2;
    CGFloat win_h = text_size.height + pad * 2;

    // Place the window on the chosen screen, avoiding the menu bar and Dock.
    // lucidosd_place works top-down, while Cocoa's y axis points up.
    NSScreen *screen = choose_screen(self.monitor);
    NSRect area = screen ? screen.visibleFrame : NSMakeRect(0, 0, 1024, 768);
    int x, y_down;
    lucidosd_place(self.pos,
                   (struct lucidosd_rect){0, 0, (int)area.size.width,
                                          (int)area.size.height},
                   (int)win_w, (int)win_h, self.offsetX, self.offsetY, &x,
                   &y_down);
    NSRect win_rect = NSMakeRect(
        area.origin.x + x, area.origin.y + area.size.height - y_down - win_h,
        win_w, win_h);

    // Draw the text and bar into an alpha-only bitmap at the screen's
    // scale: it masks the text layer. (Colour emoji, which have no outlines,
    // become solid shapes in the text colour.)
    CGFloat scale = screen ? screen.backingScaleFactor : 1;
    CGContextRef ctx = CGBitmapContextCreate(
        NULL, (size_t)ceil(win_w * scale), (size_t)ceil(win_h * scale), 8, 0,
        NULL, (CGBitmapInfo)kCGImageAlphaOnly);
    CGContextScaleCTM(ctx, scale, scale);
    CGContextSetTextMatrix(ctx, CGAffineTransformIdentity);
    CGPathRef frame_path = CGPathCreateWithRect(
        CGRectMake(pad, pad, text_size.width, text_size.height), NULL);
    CTFrameRef frame = CTFramesetterCreateFrame(
        framesetter, CFRangeMake(0, 0), frame_path, NULL);
    CTFrameDraw(frame, ctx);
    struct lucidosd_rect rects[5];
    int count =
        self.bar >= 0 ? lucidosd_bar_rects(self.bar, bar_rect, rects) : 0;
    for (int i = 0; i < count; i++) {
        CGContextFillRect(ctx, CGRectMake(rects[i].x,
                                          win_h - rects[i].y - rects[i].h,
                                          rects[i].w, rects[i].h));
    }
    CGImageRef image = CGBitmapContextCreateImage(ctx);
    CGContextRelease(ctx);
    CFRelease(frame);
    CGPathRelease(frame_path);
    CFRelease(framesetter);

    [self.window setFrame:win_rect display:NO];
    self.window.contentView.frame = NSMakeRect(0, 0, win_w, win_h);

    os_unfair_lock_lock(&_lock);
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    self.textLayer.frame = CGRectMake(0, 0, win_w, win_h);
    CALayer *mask = [CALayer layer];
    mask.frame = self.textLayer.bounds;
    mask.contents = (__bridge id)image;
    self.textLayer.mask = mask;
    self.textLayer.hidden = NO;
    [CATransaction commit];
    _visible = YES;
    os_unfair_lock_unlock(&_lock);

    [self.window display];
    [self.window orderFrontRegardless];
    CGImageRelease(image);
}

// Shows new text, removing it after duration_ms (if above 0). Main thread
// only.
- (void)showText:(NSString *)text
             bar:(double)bar
        position:(lucidosd_position_t)pos
        duration:(int)duration_ms
{
    // A timeout for the previous text must no longer hide anything
    os_unfair_lock_lock(&_lock);
    uint64_t generation = ++_generation;
    os_unfair_lock_unlock(&_lock);

    self.text = text;
    self.bar = bar;
    self.pos = pos;
    [self render];

    if (duration_ms > 0) {
        __weak LucidOSDController *weak = self;
        dispatch_after(
            dispatch_time(DISPATCH_TIME_NOW,
                          (int64_t)duration_ms * NSEC_PER_MSEC),
            dispatch_get_global_queue(QOS_CLASS_USER_INTERACTIVE, 0), ^{
              [weak expire:generation];
            });
    }
}

// Runs on a background queue when a display timeout expires
- (void)expire:(uint64_t)generation
{
    os_unfair_lock_lock(&_lock);
    BOOL current = generation == _generation && _visible && !_closed;
    if (current) {
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        self.textLayer.hidden = YES;
        [CATransaction commit];
        [CATransaction flush];
        _visible = NO;
    }
    os_unfair_lock_unlock(&_lock);
    if (!current) {
        return;
    }

    // Order the window out too, once the main thread runs
    __weak LucidOSDController *weak = self;
    dispatch_async(dispatch_get_main_queue(), ^{
      [weak orderOutIfHidden];
    });
}

- (void)orderOutIfHidden
{
    os_unfair_lock_lock(&_lock);
    BOOL hidden = !_visible && !_closed;
    os_unfair_lock_unlock(&_lock);
    if (hidden) {
        [self.window orderOut:nil];
    }
}

// Draws the text again after a change, if it is on the screen. Main thread
// only.
- (void)redraw
{
    os_unfair_lock_lock(&_lock);
    BOOL visible = _visible && !_closed;
    os_unfair_lock_unlock(&_lock);
    if (visible) {
        [self render];
    }
}

- (BOOL)isClosed
{
    os_unfair_lock_lock(&_lock);
    BOOL closed = _closed;
    os_unfair_lock_unlock(&_lock);
    return closed;
}

- (void)close
{
    os_unfair_lock_lock(&_lock);
    _closed = YES;
    _visible = NO;
    os_unfair_lock_unlock(&_lock);
    [self.window orderOut:nil];
    [self.window close];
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

static LucidOSDController *controller(lucidosd_t *osd)
{
    return (__bridge LucidOSDController *)(void *)osd;
}

// Unless error (an argument check) is set, changes the OSD on the main
// thread: now, or queued there from another thread (then skipped if the OSD
// is destroyed first). Returns error.
static lucidosd_result_t
update_on_main_thread(lucidosd_t *handle, lucidosd_result_t error,
                      void (^block)(LucidOSDController *osd))
{
    if (error) {
        return error;
    }
    LucidOSDController *osd = controller(handle);
    if ([NSThread isMainThread]) {
        block(osd);
        process_events();
    } else {
        dispatch_async(dispatch_get_main_queue(), ^{
          if (!osd.isClosed) {
              block(osd);
          }
        });
    }
    return 0;
}

static NSFont *find_font(const char *font_name, double font_size)
{
    NSString *name = [NSString stringWithUTF8String:font_name];
    NSFont *font = name ? [NSFont fontWithName:name size:font_size] : nil;
    if (!font) {
        font = [NSFont monospacedSystemFontOfSize:font_size
                                           weight:NSFontWeightRegular];
    }
    return font;
}

static LucidOSDController *create_on_main(uint32_t color, NSFont *font)
{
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

    LucidOSDController *osd = [[LucidOSDController alloc] initWithFont:font];
    [osd setColor:color];
    process_events();
    return osd;
}

lucidosd_result_t lucidosd_create(lucidosd_t **result, uint32_t color,
                                  const char *font_name, double font_size)
{
    int ret = lucidosd_check_font(result, font_name, font_size);
    if (result) {
        *result = NULL;
    }
    if (ret) {
        return ret;
    }
    NSFont *font = find_font(font_name, font_size);

    __block LucidOSDController *osd = nil;
    if (!run_on_main_thread(^{
          osd = create_on_main(color, font);
        })) {
        return LUCIDOSD_ERROR_NOT_MAIN_THREAD; // Off the main thread with no
                                               // event loop running
    }
    if (!osd) {
        return LUCIDOSD_ERROR_SYSTEM; // Failed to create window
    }
    *result = (__bridge_retained void *)osd;
    return 0;
}

lucidosd_result_t lucidosd_destroy(lucidosd_t *handle)
{
    if (!handle) {
        return LUCIDOSD_ERROR_NULL_OSD;
    }
    LucidOSDController *osd = controller(handle);
    if (!run_on_main_thread(^{
          [osd close];
          process_events();
        })) {
        return LUCIDOSD_ERROR_NOT_MAIN_THREAD; // Off the main thread with no
                                               // event loop running
    }
    CFRelease((CFTypeRef)handle); // Balances the retain in lucidosd_create
    return 0;
}

// Shows message, and a bar after it unless bar is LUCIDOSD_NO_BAR
static lucidosd_result_t show_new(lucidosd_t *handle, const char *message,
                                  double bar, lucidosd_position_t pos,
                                  int duration_ms)
{
    NSString *text = [NSString stringWithUTF8String:message];
    return update_on_main_thread(handle,
                                 text ? 0 : LUCIDOSD_ERROR_INVALID_UTF8,
                                 ^(LucidOSDController *osd) {
                                   [osd showText:text
                                             bar:bar
                                        position:pos
                                        duration:duration_ms];
                                 });
}

lucidosd_result_t lucidosd_text(lucidosd_t *handle, const char *message,
                                lucidosd_position_t pos, int duration_ms)
{
    int ret = lucidosd_check(handle, !message);
    return ret ? ret
               : show_new(handle, message, LUCIDOSD_NO_BAR, pos, duration_ms);
}

lucidosd_result_t lucidosd_bar(lucidosd_t *handle, const char *label,
                               double value, lucidosd_position_t pos,
                               int duration_ms)
{
    return handle ? show_new(handle, label ? label : "",
                             lucidosd_bar_value(value), pos, duration_ms)
                  : LUCIDOSD_ERROR_NULL_OSD;
}

lucidosd_result_t lucidosd_set_color(lucidosd_t *handle, uint32_t color)
{
    return update_on_main_thread(handle, handle ? 0 : LUCIDOSD_ERROR_NULL_OSD,
                                 ^(LucidOSDController *osd) {
                                   [osd setColor:color];
                                 });
}

lucidosd_result_t lucidosd_set_font(lucidosd_t *handle, const char *font_name,
                                    double font_size)
{
    int ret = lucidosd_check_font(handle, font_name, font_size);
    NSFont *font = ret ? nil : find_font(font_name, font_size);
    return update_on_main_thread(handle, ret, ^(LucidOSDController *osd) {
      osd.font = font;
      [osd redraw];
    });
}

lucidosd_result_t lucidosd_set_offset(lucidosd_t *handle, int x, int y)
{
    return update_on_main_thread(handle,
                                 lucidosd_check(handle, x < 0 || y < 0),
                                 ^(LucidOSDController *osd) {
                                   osd.offsetX = x;
                                   osd.offsetY = y;
                                   [osd redraw];
                                 });
}

lucidosd_result_t lucidosd_set_monitor(lucidosd_t *handle, int monitor)
{
    return update_on_main_thread(
        handle, lucidosd_check(handle, monitor < LUCIDOSD_MONITOR_POINTER),
        ^(LucidOSDController *osd) {
          osd.monitor = monitor;
          [osd redraw];
        });
}

int lucidosd_monitor_count(lucidosd_t *handle)
{
    if (!handle) {
        return LUCIDOSD_ERROR_NULL_OSD;
    }
    // Core Graphics may be used from any thread. A mirror of another
    // display is not a separate screen.
    CGDirectDisplayID displays[32];
    uint32_t found = 0;
    if (CGGetActiveDisplayList(32, displays, &found) != kCGErrorSuccess) {
        return LUCIDOSD_ERROR_SYSTEM;
    }
    int count = 0;
    for (uint32_t i = 0; i < found; i++) {
        if (CGDisplayMirrorsDisplay(displays[i]) == kCGNullDirectDisplay) {
            count++;
        }
    }
    return count;
}
