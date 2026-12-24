#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>
#import <mach/mach_time.h>

#include "core.h"
#include "version.h"
#include "ui.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define UI_FONT_PT_SMALL (22.0 * 2.0 / 3.0)
#define PRESET_COUNT     PT_PRESET_COUNT

static TimerCore g_timer;
static Settings g_settings;
static Settings g_draft;
static NSAppleScript *g_stateScript;
static NSAppleScript *g_exitScript;
static NSMutableArray<NSPanel *> *g_panels;
static NSTimer *g_pollTimer;
static EventHotKeyRef g_hkS, g_hkR, g_hkQ;
static int g_rightMargin = PT_OVERLAY_MARGIN;
static int g_topMargin = PT_OVERLAY_MARGIN;
static BOOL g_blinkActive = NO;
static CGFloat g_panelWidth = 200.0;
static int64_t g_stateCheckMs = 0;
static bool g_stateCached = false;
static bool g_stateChecked = false;

static UiLayout g_ui;
static int g_openRow = -1;
static int g_openLevel = 0;
static int g_thirdKind = 0;
static NSWindow *g_menu2;
static NSWindow *g_menu3;
static NSWindow *g_settingsWindow;
static NSTextField *g_numField;

static void mac_open_settings(void);
static void mac_rebuild_panels(void);
static void mac_reset(void);
static void mac_quit(void);
static void mac_show_about(void);

NSString *pt_nsstr(PtStrId id)
{
    return [NSString stringWithUTF8String:pt_str(id)];
}

static NSString *ppt_temp_path(void)
{
    return [NSTemporaryDirectory() stringByAppendingPathComponent:
            [NSString stringWithFormat:@"pptcountdown_%d.txt", (int)getpid()]];
}

static NSColor *color_from_bytes(const unsigned char c[3])
{
    return [NSColor colorWithCalibratedRed:c[0] / 255.0
                                     green:c[1] / 255.0
                                      blue:c[2] / 255.0
                                     alpha:1.0];
}

static void bytes_from_color(NSColor *color, unsigned char out[3])
{
    NSColor *c = [color colorUsingColorSpace:[NSColorSpace deviceRGBColorSpace]];
    out[0] = (unsigned char)round(c.redComponent * 255.0);
    out[1] = (unsigned char)round(c.greenComponent * 255.0);
    out[2] = (unsigned char)round(c.blueComponent * 255.0);
}

/* ---------- 平台适配回调：只做系统调用，业务规则全部在 core.c / ui.c ---------- */

static int64_t mac_now_ms(void)
{
    static mach_timebase_info_data_t timebase;
    static BOOL initialized = NO;
    if (!initialized) {
        mach_timebase_info(&timebase);
        initialized = YES;
    }
    uint64_t t = mach_absolute_time();
    return (int64_t)(t * timebase.numer / timebase.denom / 1000000ULL);
}

static bool mac_foreground(void)
{
    NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    return [front.bundleIdentifier isEqualToString:@"com.microsoft.Powerpoint"] ? true : false;
}

static BOOL powerpoint_fullscreen_window(void)
{
    CFArrayRef arr = CGWindowListCopyWindowInfo(
        kCGWindowListOptionOnScreenOnly | kCGWindowListExcludeDesktopElements,
        kCGNullWindowID);
    if (!arr) return NO;
    BOOL found = NO;
    for (NSDictionary *info in (__bridge NSArray *)arr) {
        NSNumber *pidNum = info[(id)kCGWindowOwnerPID];
        NSRunningApplication *app = [NSRunningApplication
            runningApplicationWithProcessIdentifier:[pidNum intValue]];
        if (![app.bundleIdentifier isEqualToString:@"com.microsoft.Powerpoint"]) continue;
        NSDictionary *bounds = info[(id)kCGWindowBounds];
        if (!bounds) continue;
        NSString *name = info[(id)kCGWindowName];
        if (name && ([name containsString:@"幻灯片放映"] ||
                     [name containsString:@"Slide Show"])) {
            found = YES;
            break;
        }
        CGFloat w = [bounds[@"Width"] doubleValue];
        CGFloat h = [bounds[@"Height"] doubleValue];
        for (NSScreen *screen in [NSScreen screens]) {
            CGFloat sw = NSWidth([screen frame]);
            CGFloat sh = NSHeight([screen frame]);
            if (w >= sw - 2 && h >= sh - 2) { found = YES; break; }
        }
        if (found) break;
    }
    CFRelease(arr);
    return found;
}

static bool mac_slideshow_active(void)
{
    if (!mac_foreground()) return false;
    /* 显示刷新仍为 100ms，AppleScript 放映状态查询节流到 300ms，避免主线程频繁跨进程调用 */
    int64_t now = mac_now_ms();
    if (g_stateChecked && now - g_stateCheckMs < 300) return g_stateCached;
    g_stateChecked = true;
    g_stateCheckMs = now;
    BOOL byWindow = powerpoint_fullscreen_window();
    NSDictionary *error = nil;
    NSAppleEventDescriptor *result = [g_stateScript executeAndReturnError:&error];
    if (result) {
        g_stateCached = [[[result stringValue] lowercaseString] isEqualToString:@"true"];
    } else {
        g_stateCached = byWindow ? true : false;
    }
    return g_stateCached;
}

static bool mac_presenter_exists(void)
{
    NSArray *apps = [NSRunningApplication
        runningApplicationsWithBundleIdentifier:@"com.microsoft.Powerpoint"];
    return apps.count > 0;
}

static void mac_beep(void)
{
    static NSSound *ding = nil;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ ding = [NSSound soundNamed:@"Glass"]; });
    if (ding) {
        [ding stop];
        [ding play];
    } else {
        NSBeep();
    }
}

static void mac_exit_slideshow(void)
{
    if (g_exitScript) {
        NSDictionary *error = nil;
        [g_exitScript executeAndReturnError:&error];
    }
}

static void mac_temp_write(const Settings *s)
{
    FILE *f = fopen([ppt_temp_path() fileSystemRepresentation], "w");
    if (!f) return;
    char buf[256];
    core_serialize_settings(s, buf, sizeof(buf));
    fputs(buf, f);
    fclose(f);
}

static void mac_temp_remove(void)
{
    remove([ppt_temp_path() fileSystemRepresentation]);
}

static CGFloat ui_font_pt_for(const Settings *s)
{
    /* 小≈14.7pt，中=22pt（原 macOS 字号），大≈29.3pt，与 Windows 三档等比 */
    return UI_FONT_PT_SMALL * ui_font_scale(s);
}

static CGFloat ui_font_pt(void)
{
    return ui_font_pt_for(&g_draft);
}

static double mac_text_width(const char *utf8)
{
    NSString *s = [NSString stringWithUTF8String:utf8];
    NSDictionary *attrs = @{ NSFontAttributeName: [NSFont systemFontOfSize:ui_font_pt()] };
    return [s sizeWithAttributes:attrs].width;
}

static CorePlatform g_core_ops = {
    mac_now_ms, mac_foreground, mac_slideshow_active, mac_presenter_exists,
    mac_beep, mac_exit_slideshow, mac_temp_write, mac_temp_remove
};

static UiMetricsOps g_ui_ops = { UI_FONT_PT_SMALL, 70, mac_text_width };

static void refresh_layout(void)
{
    g_ui_ops.font_size = ui_font_pt();
    ui_layout(&g_ui, &g_draft, g_openRow, g_thirdKind, &g_ui_ops);
}

/* ---------- 悬浮窗 ---------- */

static NSFont *timer_font(CGFloat size)
{
    /* 等宽数字：秒数变化时数字宽度恒定，避免计时画面左右跳动 */
    return [NSFont monospacedDigitSystemFontOfSize:size weight:NSFontWeightBold];
}

static CGFloat panel_height(void)
{
    return PT_OVERLAY_H * ui_timer_font_scale(&g_settings);
}

static CGFloat panel_width(void)
{
    NSDictionary *attrs = @{ NSFontAttributeName: timer_font(panel_height() - 2.0) };
    CGFloat w = [@"4:00:00" sizeWithAttributes:attrs].width;
    return w + 12.0;
}

static void place_panels(void)
{
    for (NSPanel *panel in g_panels) {
        NSScreen *ps = [panel screen] ?: [NSScreen mainScreen];
        NSRect pf = [panel frame];
        CGFloat x = NSMaxX([ps frame]) - g_rightMargin - NSWidth(pf);
        CGFloat y = NSMaxY([ps frame]) - g_topMargin - NSHeight(pf);
        [panel setFrameOrigin:NSMakePoint(x, y)];
    }
}

static void sync_drag(NSWindow *win, CGFloat newX, CGFloat newY)
{
    NSRect wf = [win frame];
    NSScreen *screen = [win screen] ?: [NSScreen mainScreen];
    NSRect sf = [screen frame];
    CGFloat minX = NSMinX(sf) + 4.0;
    CGFloat maxX = NSMaxX(sf) - 4.0 - NSWidth(wf);
    CGFloat minY = NSMinY(sf) + 4.0;
    CGFloat maxY = NSMaxY(sf) - 4.0 - NSHeight(wf);
    if (newX < minX) newX = minX;
    if (newX > maxX) newX = maxX;
    if (newY < minY) newY = minY;
    if (newY > maxY) newY = maxY;
    g_rightMargin = (int)(NSMaxX(sf) - (newX + NSWidth(wf)));
    g_topMargin = (int)(NSMaxY(sf) - (newY + NSHeight(wf)));
    place_panels();
}

static void snap_top(void)
{
    g_topMargin = PT_OVERLAY_MARGIN;
    place_panels();
}

@interface TimerView : NSView
@end

@implementation TimerView {
    NSPoint _dragStart;
    NSPoint _windowStart;
}

- (BOOL)isOpaque { return NO; }

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    (void)event;
    return YES;
}

- (void)drawRect:(NSRect)dirtyRect
{
    (void)dirtyRect;
    NSRect bounds = [self bounds];
    BOOL blink = g_blinkActive;
    BOOL transparent = g_timer.settings.transparent_bg && !blink;
    NSColor *bg = color_from_bytes(g_timer.settings.bg);
    NSColor *fg = blink ? [NSColor whiteColor] : color_from_bytes(g_timer.settings.fg);

    char buf[32];
    core_format(&g_timer, buf, sizeof(buf));
    NSString *text = [NSString stringWithUTF8String:buf];
    CGFloat fontSize = bounds.size.height - 2.0;
    if (fontSize < 8.0) fontSize = 8.0;
    NSFont *font = timer_font(fontSize);
    NSDictionary *attrs = @{
        NSForegroundColorAttributeName: fg,
        NSFontAttributeName: font
    };
    NSSize size = [text sizeWithAttributes:attrs];
    /* drawAtPoint: 以行框底部定位、基线 = p.y - font.descender；
     * 按数字大写字高 capHeight 居中，使闪烁红底上下留白一致，且闪烁与非闪烁位置不变。 */
    CGFloat baselineY = (bounds.size.height - font.capHeight) / 2.0 + font.descender;
    NSPoint p = NSMakePoint((bounds.size.width - size.width) / 2.0, baselineY);

    if (blink) {
        [[NSColor clearColor] setFill];
        NSRectFillUsingOperation(bounds, NSCompositingOperationCopy);
        CGFloat padX = 8.0;
        NSRect banner = NSMakeRect(p.x - padX, 0.0,
                                   size.width + 2.0 * padX, bounds.size.height);
        [[NSColor redColor] setFill];
        NSRectFill(banner);
    } else if (transparent) {
        [[NSColor clearColor] setFill];
        NSRectFillUsingOperation(bounds, NSCompositingOperationCopy);
    } else {
        [bg setFill];
        NSRectFill(bounds);
    }

    if (transparent) {
        const unsigned char *c = g_timer.settings.fg;
        NSColor *outline = (c[0] + c[1] + c[2]) > 380
                           ? [NSColor blackColor] : [NSColor whiteColor];
        NSDictionary *oattrs = @{
            NSForegroundColorAttributeName: outline,
            NSFontAttributeName: font,
            NSStrokeColorAttributeName: outline,
            NSStrokeWidthAttributeName: @(-3.0)
        };
        [text drawAtPoint:p withAttributes:oattrs];
    }
    [text drawAtPoint:p withAttributes:attrs];
}

- (void)mouseDown:(NSEvent *)event
{
    _dragStart = [event locationInWindow];
    _windowStart = [[self window] frame].origin;
}

- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [event locationInWindow];
    sync_drag([self window],
              _windowStart.x + (p.x - _dragStart.x),
              _windowStart.y + (p.y - _dragStart.y));
}

- (void)mouseUp:(NSEvent *)event
{
    (void)event;
    snap_top();
}

- (void)rightMouseDown:(NSEvent *)event
{
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@""];
    NSFont *font = [NSFont menuFontOfSize:ui_font_pt_for(&g_settings)];
    NSDictionary *attrs = font ? @{ NSFontAttributeName: font } : nil;
    PtStrId ids[3] = { PT_ID_MENU_SETTINGS, PT_ID_MENU_RESET, PT_ID_MENU_EXIT };
    SEL actions[3] = { @selector(menuSettings:), @selector(menuReset:), @selector(menuQuit:) };
    for (int i = 0; i < 3; i++) {
        if (i == 2) [menu addItem:[NSMenuItem separatorItem]];
        NSString *title = pt_nsstr(ids[i]);
        NSMenuItem *item = [menu addItemWithTitle:title action:actions[i] keyEquivalent:@""];
        [item setTarget:self];
        if (attrs) [item setAttributedTitle:[[NSAttributedString alloc] initWithString:title attributes:attrs]];
    }
    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

- (void)menuSettings:(id)sender { (void)sender; mac_open_settings(); }
- (void)menuReset:(id)sender { (void)sender; mac_reset(); }
- (void)menuQuit:(id)sender { (void)sender; mac_quit(); }

@end

/* ---------- 设置界面 ---------- */

@interface MenuPanel : NSWindow
@end

@implementation MenuPanel
- (BOOL)canBecomeKeyWindow { return YES; }
@end

@interface MenuView : NSView
@property (nonatomic, assign) int level;
@end

@interface SettingsView : NSView <NSWindowDelegate, NSTextFieldDelegate, NSTextViewDelegate>
@property (nonatomic, assign) BOOL modalOK;
@property (nonatomic, assign) BOOL modalQuit;
@property (nonatomic, assign) BOOL done;
- (void)applyLayout;
@end

@interface SettingsController : NSObject
- (int)run;
@end

static NSRect mac_box(UiBox b) { return NSMakeRect(b.x, b.y, b.w, b.h); }
static BOOL mac_hit(UiBox b, NSPoint p) { return NSPointInRect(p, mac_box(b)); }

static NSString *mac_row_title(int row) { return pt_nsstr(pt_row_title(row)); }
static NSString *mac_row_value(int row)
{
    char buf[128];
    pt_row_value(row, &g_draft, buf, sizeof(buf));
    return [NSString stringWithUTF8String:buf];
}

/* NSString stringWithFormat: 的 %s 按系统默认 C 编码解析，不能直接传 UTF-8 中文；
 * 统一把共享格式串的 %s 换成 %@，参数全部使用 NSString。 */
static NSString *mac_fmt(PtStrId id, ...)
{
    NSString *fmt = [pt_nsstr(id) stringByReplacingOccurrencesOfString:@"%s"
                                                            withString:@"%@"];
    va_list args;
    va_start(args, id);
    NSString *out = [[NSString alloc] initWithFormat:fmt arguments:args];
    va_end(args);
    return out;
}

static NSString *mac_row_line(int row)
{
    return mac_fmt(PT_ID_ROW_FMT, mac_row_title(row), mac_row_value(row));
}

static NSString *mac_menu2_text(int row, int k) { return pt_nsstr(pt_menu2_label(row, k)); }
static BOOL mac_menu2_child(int row, int k) { return pt_menu2_has_child(row, k); }
static NSString *mac_menu3_text(int k) { return pt_nsstr(pt_menu3_label(g_thirdKind, k)); }

static void mac_draw_btn(UiBox b, NSString *text, BOOL sel,
                         const unsigned char *fgOnly, BOOL center)
{
    NSRect r = mac_box(b);
    [[NSColor colorWithCalibratedRed:(sel ? 0.13 : 0.95)
                               green:(sel ? 0.38 : 0.95)
                                blue:(sel ? 0.78 : 0.95) alpha:1.0] setFill];
    NSRectFill(r);
    [[NSColor colorWithCalibratedWhite:0.6 alpha:1.0] setStroke];
    NSFrameRect(r);
    CGFloat tx = NSMinX(r) + g_ui.pad;
    if (fgOnly) {
        NSRect sw = NSMakeRect(tx, NSMinY(r) + g_ui.gap,
                               g_ui.swatch_w, NSHeight(r) - 2 * g_ui.gap);
        [color_from_bytes(fgOnly) setFill];
        NSRectFill(sw);
        [[NSColor colorWithCalibratedWhite:0.4 alpha:1.0] setStroke];
        NSFrameRect(sw);
        tx += g_ui.swatch_w + g_ui.swatch_gap;
    }
    NSDictionary *attrs = @{
        NSForegroundColorAttributeName: sel ? [NSColor whiteColor] : [NSColor darkGrayColor],
        NSFontAttributeName: [NSFont systemFontOfSize:ui_font_pt()]
    };
    NSSize s = [text sizeWithAttributes:attrs];
    if (center) tx = NSMinX(r) + (NSWidth(r) - s.width) / 2.0;
    [text drawAtPoint:NSMakePoint(tx, NSMidY(r) - s.height / 2.0) withAttributes:attrs];
}

static void mac_close_menus(SettingsView *view)
{
    g_openRow = -1;
    g_openLevel = 0;
    refresh_layout();
    [g_menu2 orderOut:nil];
    [g_menu3 orderOut:nil];
    [g_numField setHidden:YES];
    [view setNeedsDisplay:YES];
}

static void mac_show_menu2(SettingsView *view, int row)
{
    g_openRow = row;
    g_openLevel = 1;
    refresh_layout();
    [g_menu3 orderOut:nil];
    [g_numField setHidden:YES];
    NSRect mainFrame = [[view window] frame];
    NSRect rowScreen = [[view window] convertRectToScreen:
                        [view convertRect:mac_box(g_ui.rows[row]) toView:nil]];
    NSRect r2 = NSMakeRect(NSMaxX(mainFrame) - 2,
                           NSMaxY(rowScreen) - g_ui.pad - g_ui.menu2_h,
                           g_ui.menu2_w, g_ui.menu2_h);
    [g_menu2 setFrame:r2 display:YES];
    [g_menu2 orderFront:nil];
    [g_menu2.contentView setNeedsDisplay:YES];
    [g_menu2.contentView displayIfNeeded];
    [view setNeedsDisplay:YES];
}

static void mac_show_menu3(int item)
{
    g_openLevel = 2;
    refresh_layout();
    NSRect r2 = [g_menu2 frame];
    UiBox ib = g_ui.menu2_items[item];
    NSRect r3 = NSMakeRect(NSMaxX(r2) - 2, NSMaxY(r2) - ib.y - g_ui.menu3_h,
                           g_ui.menu3_w, g_ui.menu3_h);
    [g_menu3 setFrame:r3 display:YES];
    [g_menu3 orderFront:nil];
    if (g_thirdKind == 0) {
        UiBox eb = g_ui.menu3_items[0];
        [g_numField setHidden:NO];
        [g_numField setFrame:NSMakeRect(g_ui.pad, eb.y, g_ui.edit_w, g_ui.item_h)];
        [g_numField setStringValue:[NSString stringWithFormat:@"%d",
            g_openRow == PT_ROW_TIME ? g_draft.duration_min : g_draft.opacity]];
        [[g_menu3 firstResponder] resignFirstResponder];
        [g_menu3 makeKeyAndOrderFront:nil];
        [g_menu3 makeFirstResponder:g_numField];
    } else {
        [g_numField setHidden:YES];
    }
    [g_menu3.contentView setNeedsDisplay:YES];
    [g_menu3.contentView displayIfNeeded];
}

@implementation MenuView

- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)dirtyRect
{
    (void)dirtyRect;
    NSRect bounds = [self bounds];
    [[NSColor colorWithCalibratedWhite:0.97 alpha:1.0] setFill];
    NSRectFill(bounds);
    if (self.level == 2) {
        if (g_openRow < 0) return;
        int n = pt_menu2_count(g_openRow);
        for (int k = 0; k < n; k++) {
            UiBox b = g_ui.menu2_items[k];
            NSString *label = [NSString stringWithFormat:@"%@%@",
                mac_menu2_text(g_openRow, k),
                mac_menu2_child(g_openRow, k) ? @" ▸" : @""];
            BOOL sel = (mac_menu2_child(g_openRow, k) && g_openLevel == 2)
                       || pt_menu2_selected(g_openRow, k, &g_draft);
            mac_draw_btn(b, label, sel,
                         g_openRow == PT_ROW_COLOR && k < PRESET_COUNT ? pt_presets()[k].fg : NULL, NO);
            if (g_openRow == PT_ROW_ACTION && k == 2) {
                NSRect sep = NSMakeRect(b.x + g_ui.gap, b.y + b.h + 1,
                                        b.w - 2 * g_ui.gap, 1);
                [[NSColor colorWithCalibratedWhite:0.75 alpha:1.0] setFill];
                NSRectFill(sep);
            }
        }
    } else {
        if (g_openLevel != 2) return;
        int n = pt_menu3_count(g_thirdKind);
        for (int k = 0; k < n; k++) {
            UiBox b = g_ui.menu3_items[k];
            if (g_thirdKind == 0 && k == 0) mac_draw_btn(b, pt_nsstr(PT_ID_CONFIRM_NUM), NO, NULL, NO);
            else mac_draw_btn(b, mac_menu3_text(k),
                    (g_thirdKind == 1 && k == 0 && g_draft.transparent_bg)
                    || (g_thirdKind == 2 && g_draft.sound_on == (k == 0)), NULL, NO);
        }
    }
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    SettingsView *sv = (SettingsView *)[[self window] delegate];
    if (self.level == 2) {
        if (g_openRow < 0) return;
        int n = pt_menu2_count(g_openRow);
        for (int k = 0; k < n; k++) {
            if (!mac_hit(g_ui.menu2_items[k], p)) continue;
            if (mac_menu2_child(g_openRow, k)) {
                g_thirdKind = (g_openRow == PT_ROW_ACTION) ? 2 : (g_openRow == PT_ROW_COLOR ? 1 : 0);
                mac_show_menu3(k);
            } else {
                int row = g_openRow;
                ui_apply_menu2(&g_draft, row, k);
                mac_close_menus(sv);
                if (row == PT_ROW_UI_FONT) [sv applyLayout];
            }
            return;
        }
    } else {
        if (g_openLevel != 2) return;
        int n = pt_menu3_count(g_thirdKind);
        for (int k = 0; k < n; k++) {
            if (!mac_hit(g_ui.menu3_items[k], p)) continue;
            if (g_thirdKind == 0) {
                int v = 0;
                int min = (g_openRow == PT_ROW_TIME) ? PT_DURATION_MIN : PT_OPACITY_MIN;
                int max = (g_openRow == PT_ROW_TIME) ? PT_DURATION_MAX : PT_OPACITY_MAX;
                if (!ui_parse_custom_int([[g_numField stringValue] UTF8String], min, max, &v)) {
                    NSBeep(); return;
                }
                ui_apply_menu3(&g_draft, g_openRow, 0, k, v);
                mac_close_menus(sv);
            } else if (g_thirdKind == 1) {
                if (k == 0) { g_draft.transparent_bg = true; [self setNeedsDisplay:YES]; }
                else if (k == 1 || k == 2) {
                    NSColorPanel *panel = [NSColorPanel sharedColorPanel];
                    [panel setColor:color_from_bytes(k == 1 ? g_draft.bg : g_draft.fg)];
                    [panel setTarget:self];
                    [panel setAction:k == 1 ? @selector(pickBg:) : @selector(pickFg:)];
                    [panel orderFront:nil];
                } else mac_close_menus(sv);
            } else {
                ui_apply_menu3(&g_draft, g_openRow, 2, k, 0);
                mac_close_menus(sv);
            }
            return;
        }
    }
}

- (void)pickBg:(id)sender
{
    unsigned char rgb[3];
    bytes_from_color([(NSColorPanel *)sender color], rgb);
    ui_set_bg(&g_draft, rgb);
    [self setNeedsDisplay:YES];
}

- (void)pickFg:(id)sender
{
    unsigned char rgb[3];
    bytes_from_color([(NSColorPanel *)sender color], rgb);
    ui_set_fg(&g_draft, rgb);
    [self setNeedsDisplay:YES];
}

@end

@implementation SettingsView

- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)dirtyRect
{
    (void)dirtyRect;
    [[NSColor whiteColor] setFill];
    NSRectFill([self bounds]);
    for (int i = 0; i < PT_ROW_COUNT; i++) {
        mac_draw_btn(g_ui.rows[i], mac_row_line(i), g_openRow == i, NULL, NO);
    }
    mac_draw_btn(g_ui.b_zh, pt_nsstr(PT_ID_BTN_ZH), pt_lang() == PT_LANG_ZH, NULL, YES);
    mac_draw_btn(g_ui.b_en, pt_nsstr(PT_ID_BTN_EN), pt_lang() == PT_LANG_EN, NULL, YES);
    mac_draw_btn(g_ui.b_readme, pt_nsstr(PT_ID_BTN_README), NO, NULL, YES);
    int active = ui_profile_index(&g_draft);
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        mac_draw_btn(g_ui.b_preset[i],
                     pt_nsstr((PtStrId)(PT_ID_BTN_PROFILE_GENTLE + i)), active == i, NULL, YES);
    }
    mac_draw_btn(g_ui.b_ok, pt_nsstr(PT_ID_BTN_OK), YES, NULL, YES);
    mac_draw_btn(g_ui.b_cancel, pt_nsstr(PT_ID_BTN_EXIT), NO, NULL, YES);
    mac_draw_btn(g_ui.b_about, pt_nsstr(PT_ID_BTN_ABOUT), NO, NULL, YES);
}

- (void)applyLayout
{
    refresh_layout();
    [g_numField setFont:[NSFont systemFontOfSize:ui_font_pt()]];
    [g_settingsWindow setContentSize:NSMakeSize(g_ui.main_w, g_ui.main_h)];
    [self setFrame:NSMakeRect(0, 0, g_ui.main_w, g_ui.main_h)];
    [g_settingsWindow setTitle:mac_fmt(PT_ID_APP_TITLE_FMT,
        [NSString stringWithUTF8String:PPTCOUNTDOWN_VERSION_STRING])];
    [self setNeedsDisplay:YES];
    [g_menu2.contentView setNeedsDisplay:YES];
    [g_menu3.contentView setNeedsDisplay:YES];
}

- (void)applyLang:(PtLang)lang
{
    pt_set_lang(lang);
    mac_close_menus(self);
    [self applyLayout];
}

- (BOOL)control:(NSControl *)control textShouldBeginEditing:(NSText *)fieldEditor
{
    if (control == g_numField && [fieldEditor isKindOfClass:[NSTextView class]]) {
        [(NSTextView *)fieldEditor setDelegate:self];
        [(NSTextView *)fieldEditor setTextColor:[NSColor blackColor]];
    }
    return YES;
}

- (BOOL)textView:(NSTextView *)textView shouldChangeTextInRange:(NSRange)range
replacementString:(NSString *)string
{
    NSCharacterSet *digits = [NSCharacterSet decimalDigitCharacterSet];
    for (NSUInteger i = 0; i < [string length]; i++) {
        if (![digits characterIsMember:[string characterAtIndex:i]]) return NO;
    }
    NSString *next = [[textView string] stringByReplacingCharactersInRange:range
                                                              withString:string];
    return [next length] <= 3;
}

- (void)numFieldReturn:(id)sender
{
    (void)sender;
    if (g_thirdKind != 0) return;
    int v = 0;
    int min = (g_openRow == PT_ROW_TIME) ? PT_DURATION_MIN : PT_OPACITY_MIN;
    int max = (g_openRow == PT_ROW_TIME) ? PT_DURATION_MAX : PT_OPACITY_MAX;
    if (!ui_parse_custom_int([[g_numField stringValue] UTF8String], min, max, &v)) {
        NSBeep(); return;
    }
    ui_apply_menu3(&g_draft, g_openRow, 0, 0, v);
    mac_close_menus(self);
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    if (mac_hit(g_ui.b_zh, p)) { [self applyLang:PT_LANG_ZH]; return; }
    if (mac_hit(g_ui.b_en, p)) { [self applyLang:PT_LANG_EN]; return; }
    if (mac_hit(g_ui.b_readme, p)) {
        NSString *url = [NSString stringWithUTF8String:PPTCOUNTDOWN_GITHUB_README_URL];
        [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:url]];
        return;
    }
    if (mac_hit(g_ui.b_ok, p)) { self.modalOK = YES; self.done = YES; return; }
    if (mac_hit(g_ui.b_cancel, p)) { self.modalQuit = YES; self.done = YES; return; }
    if (mac_hit(g_ui.b_about, p)) { mac_show_about(); return; }
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        if (mac_hit(g_ui.b_preset[i], p)) {
            ui_apply_profile(&g_draft, i);
            mac_close_menus(self);
            [self applyLayout];
            return;
        }
    }
    for (int i = 0; i < PT_ROW_COUNT; i++) {
        if (mac_hit(g_ui.rows[i], p)) {
            if (g_openRow == i) mac_close_menus(self);
            else mac_show_menu2(self, i);
            return;
        }
    }
    mac_close_menus(self);
}

- (BOOL)windowShouldClose:(NSWindow *)sender
{
    (void)sender;
    self.modalQuit = YES;
    self.done = YES;
    return YES;
}

@end

@implementation SettingsController

- (int)run
{
    g_draft = g_settings;
    g_openRow = -1;
    g_openLevel = 0;
    refresh_layout();

    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, g_ui.main_w, g_ui.main_h)
                                              styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
    g_settingsWindow = w;
    [w setTitle:mac_fmt(PT_ID_APP_TITLE_FMT,
        [NSString stringWithUTF8String:PPTCOUNTDOWN_VERSION_STRING], nil)];
    [w center];
    SettingsView *view = [[SettingsView alloc] initWithFrame:[[w contentView] bounds]];
    [w setContentView:view];
    [w setDelegate:view];

    g_menu2 = [[MenuPanel alloc] initWithContentRect:NSMakeRect(0, 0, g_ui.menu2_w, g_ui.menu2_h)
                                          styleMask:NSWindowStyleMaskBorderless
                                            backing:NSBackingStoreBuffered
                                              defer:YES];
    [g_menu2 setLevel:NSFloatingWindowLevel + 1];
    [g_menu2 setDelegate:view];
    MenuView *m2 = [[MenuView alloc] initWithFrame:NSMakeRect(0, 0, g_ui.menu2_w, g_ui.menu2_h)];
    m2.level = 2;
    [g_menu2 setContentView:m2];

    g_menu3 = [[MenuPanel alloc] initWithContentRect:NSMakeRect(0, 0, g_ui.menu3_w, g_ui.menu3_h)
                                          styleMask:NSWindowStyleMaskBorderless
                                            backing:NSBackingStoreBuffered
                                              defer:YES];
    [g_menu3 setLevel:NSFloatingWindowLevel + 2];
    [g_menu3 setDelegate:view];
    MenuView *m3 = [[MenuView alloc] initWithFrame:NSMakeRect(0, 0, g_ui.menu3_w, g_ui.menu3_h)];
    m3.level = 3;
    [g_menu3 setContentView:m3];

    g_numField = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, g_ui.edit_w, g_ui.item_h)];
    [g_numField setFont:[NSFont systemFontOfSize:ui_font_pt()]];
    /* 设置界面整体为浅色，强制 Aqua 外观，避免深色模式下白字浅底不可读 */
    [g_numField setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameAqua]];
    [g_numField setTextColor:[NSColor blackColor]];
    [g_numField setBackgroundColor:[NSColor whiteColor]];
    [g_numField setBezeled:YES];
    [g_numField setDrawsBackground:YES];
    [g_numField setEditable:YES];
    [g_numField setHidden:YES];
    [g_numField setTarget:view];
    [g_numField setAction:@selector(numFieldReturn:)];
    [g_numField setDelegate:view];
    [g_menu3.contentView addSubview:g_numField];

    view.modalOK = NO;
    view.done = NO;
    /* 设置窗口打开期间临时进入 Regular，使 ⌘⌥S / ⌘Tab 能找到并前置窗口；
     * 关闭后恢复 Accessory，保持悬浮窗不抢演示软件焦点。 */
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    [NSApp activateIgnoringOtherApps:YES];
    [w makeKeyAndOrderFront:nil];

    while (!view.done) {
        NSEvent *ev = [NSApp nextEventMatchingMask:NSEventMaskAny
                                         untilDate:[NSDate distantFuture]
                                            inMode:NSDefaultRunLoopMode
                                           dequeue:YES];
        if (!ev) continue;
        if ([ev type] == NSEventTypeKeyDown && [ev keyCode] == 53) {
            /* Esc：先收起已展开的菜单，否则退出程序 */
            if (g_openLevel > 0) mac_close_menus(view);
            else { view.modalQuit = YES; view.done = YES; }
            continue;
        }
        if ([ev type] == NSEventTypeLeftMouseDown) {
            NSWindow *ew = [ev window];
            NSPoint p = [ev locationInWindow];
            NSPoint pv = [g_menu3.contentView convertPoint:p fromView:nil];
            if (ew == g_menu3 && [g_numField isHidden] == NO &&
                NSPointInRect(pv, [g_numField frame])) {
                [NSApp sendEvent:ev];
                continue;
            }
            if (ew == g_menu2 || ew == g_menu3) {
                [[ew contentView] mouseDown:ev];
                continue;
            }
            if (ew == w) {
                /* 仅拦截内容区点击；标题栏（含关闭按钮）交给 NSApp 正常处理 */
                NSPoint cv = [view convertPoint:p fromView:nil];
                if (NSPointInRect(cv, [view bounds])) {
                    [view mouseDown:ev];
                    continue;
                }
            }
        }
        [NSApp sendEvent:ev];
    }
    [g_menu2 orderOut:nil];
    [g_menu3 orderOut:nil];
    [w orderOut:nil];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
    if (view.modalOK) g_settings = g_draft;
    return view.modalOK ? 1 : 0;
}

@end

static void mac_cleanup(void)
{
    mac_temp_remove();
}

static void mac_open_settings(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        SettingsController *sc = [[SettingsController alloc] init];
        int result = [sc run];
        if (result == 0) {
            mac_quit();
        } else if (result == 1) {
            core_start(&g_timer, &g_settings);
            g_core_ops.temp_write(&g_timer.settings);
            mac_rebuild_panels();
        }
    });
}

static void mac_reset(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        core_reset(&g_timer);
    });
}

static void mac_quit(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        mac_cleanup();
        [NSApp terminate:nil];
    });
}

@interface AboutLinkHandler : NSObject <NSTextViewDelegate>
@property (nonatomic, strong) NSURL *url;
@end

@implementation AboutLinkHandler
- (BOOL)textView:(NSTextView *)textView clickedOnLink:(id)link atIndex:(NSUInteger)charIndex
{
    (void)textView; (void)link; (void)charIndex;
    [[NSWorkspace sharedWorkspace] openURL:self.url];
    return YES;
}
@end

static void mac_show_about(void)
{
    dispatch_async(dispatch_get_main_queue(), ^{
        NSAlert *alert = [[NSAlert alloc] init];
        [alert setAlertStyle:NSAlertStyleInformational];
        [alert setMessageText:pt_nsstr(PT_ID_ABOUT_TITLE)];
        [alert setInformativeText:mac_fmt(PT_ID_ABOUT_BODY_FMT,
            [NSString stringWithUTF8String:PPTCOUNTDOWN_VERSION_STRING],
            pt_nsstr(PT_ID_COPYRIGHT))];
        [alert addButtonWithTitle:pt_nsstr(PT_ID_OK_ALERT)];

        NSString *path = [NSString stringWithUTF8String:PPTCOUNTDOWN_GITHUB_PATH];
        NSURL *url = [NSURL URLWithString:
            [NSString stringWithUTF8String:PPTCOUNTDOWN_GITHUB_README_URL]];
        AboutLinkHandler *handler = [[AboutLinkHandler alloc] init];
        handler.url = url;
        NSTextView *linkView = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 360, 22)];
        [linkView setEditable:NO];
        [linkView setSelectable:YES];
        [linkView setDrawsBackground:NO];
        [linkView setTextContainerInset:NSZeroSize];
        NSColor *bodyColor = [NSColor textColor];
        NSDictionary *attrs = @{
            NSLinkAttributeName: url,
            NSForegroundColorAttributeName: bodyColor,
            NSUnderlineStyleAttributeName: @(NSUnderlineStyleSingle),
            NSFontAttributeName: [NSFont systemFontOfSize:13]
        };
        /* NSTextView 默认 linkTextAttributes 会把链接染成蓝色，需显式覆盖 */
        [linkView setLinkTextAttributes:@{
            NSForegroundColorAttributeName: bodyColor,
            NSUnderlineStyleAttributeName: @(NSUnderlineStyleSingle),
            NSCursorAttributeName: [NSCursor pointingHandCursor]
        }];
        NSString *label = [NSString stringWithFormat:@"%@%@",
            pt_nsstr(PT_ID_GITHUB_LABEL), path];
        [[linkView textStorage] setAttributedString:
            [[NSAttributedString alloc] initWithString:label attributes:attrs]];
        [linkView setDelegate:handler];
        [alert setAccessoryView:linkView];
        [alert runModal];
        (void)handler; /* 保持 delegate 在模态期间存活 */
    });
}

static OSStatus hotkey_handler(EventHandlerCallRef next, EventRef event, void *data)
{
    (void)next;
    (void)data;
    if (GetEventClass(event) != kEventClassKeyboard ||
        GetEventKind(event) != kEventHotKeyPressed) {
        return noErr;
    }
    EventHotKeyID hk;
    GetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID,
                      NULL, sizeof(hk), NULL, &hk);
    if (hk.signature != 'pptt') return noErr;
    if (hk.id == 1) mac_open_settings();
    else if (hk.id == 2) mac_reset();
    else if (hk.id == 3) mac_quit();
    return noErr;
}

static void register_hotkeys(void)
{
    EventTypeSpec spec = { kEventClassKeyboard, kEventHotKeyPressed };
    InstallApplicationEventHandler(NewEventHandlerUPP(hotkey_handler), 1, &spec, NULL, NULL);
    EventHotKeyID ids[3] = { {'pptt', 1}, {'pptt', 2}, {'pptt', 3} };
    UInt32 keys[3] = { kVK_ANSI_S, kVK_ANSI_R, kVK_ANSI_Q };
    EventHotKeyRef *refs[3] = { &g_hkS, &g_hkR, &g_hkQ };
    for (int i = 0; i < 3; i++) {
        RegisterEventHotKey(keys[i], cmdKey + optionKey, ids[i],
                            GetApplicationEventTarget(), 0, refs[i]);
    }
}

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation AppDelegate

- (void)createPanels
{
    g_panels = [NSMutableArray array];
    NSArray<NSScreen *> *screens = [NSScreen screens];
    int count = (int)screens.count;
    for (int i = 0; i < count; i++) {
        NSScreen *screen = screens[i];
        if (!g_settings.show_ext && ![screen isEqual:[NSScreen mainScreen]]) continue;
        NSRect sf = [screen frame];
        NSPanel *panel = [[NSPanel alloc]
            initWithContentRect:NSMakeRect(0, 0, g_panelWidth, panel_height())
                      styleMask:NSWindowStyleMaskNonactivatingPanel | NSWindowStyleMaskBorderless
                        backing:NSBackingStoreBuffered
                          defer:NO
                         screen:screen];
        [panel setLevel:NSFloatingWindowLevel + 1];
        [panel setCollectionBehavior:
            NSWindowCollectionBehaviorCanJoinAllSpaces |
            NSWindowCollectionBehaviorFullScreenAuxiliary |
            NSWindowCollectionBehaviorStationary];
        [panel setAlphaValue:g_timer.settings.opacity / 100.0];
        [panel setOpaque:NO];
        [panel setBackgroundColor:[NSColor clearColor]];
        [panel setContentView:[[TimerView alloc] initWithFrame:
            NSMakeRect(0, 0, g_panelWidth, panel_height())]];
        CGFloat x = NSMaxX(sf) - g_rightMargin - g_panelWidth;
        CGFloat y = NSMaxY(sf) - g_topMargin - panel_height();
        [panel setFrameOrigin:NSMakePoint(x, y)];
        [panel orderFrontRegardless];
        [g_panels addObject:panel];
    }
}

- (void)rebuildPanels
{
    g_panelWidth = panel_width();
    for (NSPanel *panel in g_panels) [panel orderOut:nil];
    [g_panels removeAllObjects];
    [self createPanels];
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
    (void)notification;
    [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];

    /* 单实例：与 Windows 命名互斥体一致，已有同 bundle ID 进程则唤起并退出 */
    NSString *bundleId = [[NSBundle mainBundle] bundleIdentifier];
    pid_t selfPid = [[NSProcessInfo processInfo] processIdentifier];
    for (NSRunningApplication *other in
         [NSRunningApplication runningApplicationsWithBundleIdentifier:bundleId]) {
        if (other.processIdentifier != selfPid) {
            [other activateWithOptions:NSApplicationActivateIgnoringOtherApps];
            [NSApp terminate:nil];
            return;
        }
    }

    NSString *stateSource =
        @"tell application \"Microsoft PowerPoint\"\n"
        @"  get (slide state of slide show view of slide show window of active presentation) is slide show state running\n"
        @"end tell";
    NSString *exitSource =
        @"tell application \"Microsoft PowerPoint\"\n"
        @"  exit slide show slide show view of slide show window of active presentation\n"
        @"end tell";
    g_stateScript = [[NSAppleScript alloc] initWithSource:stateSource];
    g_exitScript = [[NSAppleScript alloc] initWithSource:exitSource];

    core_set_platform(&g_core_ops);
    settings_defaults(&g_settings);
    SettingsController *sc = [[SettingsController alloc] init];
    if (![sc run]) {
        mac_cleanup();
        [NSApp terminate:nil];
        return;
    }

    core_init(&g_timer, &g_settings);
    core_start(&g_timer, &g_settings);
    g_core_ops.temp_write(&g_timer.settings);

    g_panelWidth = panel_width();
    [self createPanels];
    register_hotkeys();

    g_pollTimer = [NSTimer scheduledTimerWithTimeInterval:0.1
                                                   target:self
                                                 selector:@selector(poll:)
                                                 userInfo:nil
                                                  repeats:YES];

    [[[NSWorkspace sharedWorkspace] notificationCenter]
        addObserverForName:NSWorkspaceDidTerminateApplicationNotification
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification *note) {
                    NSRunningApplication *app = note.userInfo[@"NSWorkspaceApplicationKey"];
                    if (g_timer.saw_presenter &&
                        [app.bundleIdentifier isEqualToString:@"com.microsoft.Powerpoint"]) {
                        mac_quit();
                    }
                }];
}

- (void)poll:(NSTimer *)timer
{
    (void)timer;
    CoreDisplaySig sig;
    bool changed = false;
    core_poll(&g_timer, &sig, &changed);
    g_blinkActive = sig.blink_active;

    if (changed) {
        BOOL show = sig.show ? YES : NO;
        for (NSPanel *panel in g_panels) {
            if (show) [panel orderFrontRegardless];
            else [panel orderOut:nil];
            [panel setAlphaValue:sig.opacity / 100.0];
            if (show) [panel.contentView setNeedsDisplay:YES];
        }
    }
}

static void mac_rebuild_panels(void)
{
    AppDelegate *d = (AppDelegate *)[NSApp delegate];
    [d rebuildPanels];
}

- (void)applicationWillTerminate:(NSNotification *)notification
{
    (void)notification;
    mac_cleanup();
}

@end

int main(int argc, const char *argv[])
{
    (void)argc; (void)argv;
    @autoreleasepool {
        NSApplication *app = [NSApplication sharedApplication];
        AppDelegate *delegate = [[AppDelegate alloc] init];
        [app setDelegate:delegate];
        [app run];
    }
    return 0;
}
