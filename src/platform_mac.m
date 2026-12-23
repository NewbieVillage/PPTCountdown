#import <Cocoa/Cocoa.h>
#import <Carbon/Carbon.h>
#import <CoreGraphics/CoreGraphics.h>

#include "core.h"
#include "version.h"

#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static TimerCore g_timer;
static Settings g_settings;
static BeepSeq g_beepseq;
static NSAppleScript *g_stateScript;
static NSAppleScript *g_exitScript;
static NSMutableArray<NSPanel *> *g_panels;
static NSTimer *g_pollTimer;
static NSTimer *g_blinkTimer;
static EventHotKeyRef g_hkS, g_hkR, g_hkQ;
static int g_rightMargin = 8;
static int g_topMargin = 8;
static BOOL g_blinkOn = YES;
static BOOL g_blinkActive = NO;
static BOOL g_slideshowRunning = NO;
static BOOL g_sawPresenter = NO;
static const CGFloat kPanelHeight = 72.0;
static CGFloat g_panelWidth = 200.0;

typedef struct {
    char text[32];
    int opacity;
    BOOL transparent;
    BOOL blink_active;
    unsigned char fg[3];
    unsigned char bg[3];
} OverlaySig;

static OverlaySig g_last_sig;
static BOOL g_sig_valid = NO;

#define PRESET_COUNT PT_PRESET_COUNT

NSString *pt_nsstr(PtStrId id)
{
    return [NSString stringWithUTF8String:pt_str(id)];
}

static NSString *ppt_temp_path(void)
{
    return [NSTemporaryDirectory() stringByAppendingPathComponent:
            [NSString stringWithFormat:@"pptcountdown_%d.txt", (int)getpid()]];
}

static void write_temp(const Settings *s)
{
    FILE *f = fopen([ppt_temp_path() fileSystemRepresentation], "w");
    if (!f) return;
    fprintf(f, "duration=%d\n", s->duration_min);
    fprintf(f, "bg=%d,%d,%d\n", s->bg[0], s->bg[1], s->bg[2]);
    fprintf(f, "fg=%d,%d,%d\n", s->fg[0], s->fg[1], s->fg[2]);
    fprintf(f, "transparent=%d\n", s->transparent_bg ? 1 : 0);
    fprintf(f, "opacity=%d\n", s->opacity);
    fprintf(f, "action=%d\n", (int)s->end_action);
    fprintf(f, "sound=%d\n", s->sound_on ? 1 : 0);
    fclose(f);
}

static void remove_temp(void)
{
    remove([ppt_temp_path() fileSystemRepresentation]);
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

static void mac_open_settings(void);
static void mac_reset(void);
static void mac_quit(void);
static void mac_show_about(void);

static NSFont *timer_font(CGFloat size)
{
    /* 等宽数字：秒数变化时数字宽度恒定，避免计时画面左右跳动 */
    return [NSFont monospacedDigitSystemFontOfSize:size weight:NSFontWeightBold];
}

static CGFloat panel_width(void)
{
    NSDictionary *attrs = @{ NSFontAttributeName: timer_font(kPanelHeight - 2.0) };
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
    g_topMargin = 8;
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
    NSPoint p = NSMakePoint((bounds.size.width - size.width) / 2.0,
                            (bounds.size.height - size.height) / 2.0);

    if (blink) {
        /* 闪烁红底只覆盖数字宽度 + 少量留白，不铺满整条窗口横幅 */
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
    [menu addItemWithTitle:pt_nsstr(PT_ID_MENU_SETTINGS) action:@selector(menuSettings:) keyEquivalent:@""];
    [menu addItemWithTitle:pt_nsstr(PT_ID_MENU_RESET) action:@selector(menuReset:) keyEquivalent:@""];
    [menu addItem:[NSMenuItem separatorItem]];
    [menu addItemWithTitle:pt_nsstr(PT_ID_MENU_EXIT) action:@selector(menuQuit:) keyEquivalent:@""];
    for (NSMenuItem *item in [menu itemArray]) [item setTarget:self];
    [NSMenu popUpContextMenu:menu withEvent:event forView:self];
}

- (void)menuSettings:(id)sender { (void)sender; mac_open_settings(); }
- (void)menuReset:(id)sender { (void)sender; mac_reset(); }
- (void)menuQuit:(id)sender { (void)sender; mac_quit(); }

@end

/* 逐级向右展开的设置界面：尺寸全部由字体度量与文本实测宽度推导 */
#define UI_FONT_PT    22.0

static Settings g_draft;
static int g_openRow = -1;
static int g_openLevel = 0;
static int g_thirdKind = 0;
static NSWindow *g_menu2;
static NSWindow *g_menu3;
static NSWindow *g_settingsWindow;
static NSTextField *g_numField;

typedef struct {
    CGFloat pad, gap, item_h, row_h, swatch_w, swatch_gap, arrow_w, edit_w;
    NSRect rows[4];
    NSRect bDefault, bAbout, bZh, bEn, bOk, bCancel;
    CGFloat main_w, main_h;
    CGFloat menu2_w, menu2_h;
    CGFloat menu3_w, menu3_h;
} MacUi;

static MacUi g_ui;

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
@end

@interface SettingsController : NSObject
- (int)run;
@end

static NSRect mac_box(CGFloat x, CGFloat y, CGFloat w, CGFloat h)
{
    return NSMakeRect(x, y, w, h);
}

static BOOL mac_hit(NSRect r, NSPoint p)
{
    return NSPointInRect(p, r);
}

static NSString *mac_row_title(int row)
{
    return pt_nsstr(pt_row_title(row));
}

static NSString *mac_row_value(int row)
{
    char buf[128];
    pt_row_value(row, &g_draft, buf, sizeof(buf));
    return [NSString stringWithUTF8String:buf];
}

/* NSString stringWithFormat: 的 %s 按系统默认 C 编码解析，不能直接传 UTF-8 中文；
 * 统一把共享格式串的 %s 换成 %@，参数全部使用 NSString。 */
static NSString *mac_fmt(PtStrId id, NSString *a, NSString *b)
{
    NSString *fmt = [pt_nsstr(id) stringByReplacingOccurrencesOfString:@"%s"
                                                            withString:@"%@"];
    return [NSString stringWithFormat:fmt, a, b];
}

static NSString *mac_row_line(int row)
{
    return mac_fmt(PT_ID_ROW_FMT, mac_row_title(row), mac_row_value(row));
}

/* 自定义输入只允许最多 3 位纯整数，杜绝小数、负号与超大数 */
static BOOL mac_parse_int(NSTextField *field, int *out)
{
    const char *s = [[field stringValue] UTF8String];
    if (!s || !*s || strlen(s) > 3) return NO;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') return NO;
    }
    *out = atoi(s);
    return YES;
}

static int mac_menu2_count(int row) { return pt_menu2_count(row); }
static NSString *mac_menu2_text(int row, int k) { return pt_nsstr(pt_menu2_label(row, k)); }
static BOOL mac_menu2_selected(int row, int k) { return pt_menu2_selected(row, k, &g_draft); }
static BOOL mac_menu2_child(int row, int k) { return pt_menu2_has_child(row, k); }
static int mac_menu3_count(void) { return pt_menu3_count(g_thirdKind); }
static NSString *mac_menu3_text(int k) { return pt_nsstr(pt_menu3_label(g_thirdKind, k)); }

static CGFloat mac_text_w(NSString *s)
{
    NSDictionary *attrs = @{ NSFontAttributeName: [NSFont systemFontOfSize:UI_FONT_PT] };
    return [s sizeWithAttributes:attrs].width;
}

static CGFloat mac_btn_w(const MacUi *m, NSString *s, BOOL swatch, BOOL arrow)
{
    CGFloat w = mac_text_w(s) + 2 * m->pad + 2;
    if (swatch) w += m->swatch_w + m->swatch_gap;
    if (arrow) w += m->arrow_w;
    return w;
}

static void mac_metrics(MacUi *m)
{
    m->pad = UI_FONT_PT * 0.36;
    m->gap = UI_FONT_PT * 0.18;
    m->item_h = UI_FONT_PT + 2 * m->gap + 2;
    m->row_h = m->item_h + m->gap / 2;
    m->swatch_w = UI_FONT_PT * 0.85;
    m->swatch_gap = m->pad / 2;
    m->arrow_w = UI_FONT_PT * 0.7;
    m->edit_w = mac_text_w(@"888") + 14; /* 最多 3 位数字 + 边框内留白 */

    CGFloat need = 0;
    for (int i = 0; i < 4; i++) {
        NSString *line = mac_row_line(i);
        CGFloat w = mac_btn_w(m, line, NO, NO);
        if (w > need) need = w;
    }
    CGFloat w1 = mac_btn_w(m, pt_nsstr(PT_ID_BTN_DEFAULT), NO, NO);
    CGFloat w2 = mac_btn_w(m, pt_nsstr(PT_ID_BTN_OK), NO, NO);
    CGFloat w3 = mac_btn_w(m, pt_nsstr(PT_ID_BTN_EXIT), NO, NO);
    CGFloat bottom = w1 + w2 + w3 + 2 * m->gap;
    if (bottom > need) need = bottom;
    CGFloat wa = mac_btn_w(m, pt_nsstr(PT_ID_BTN_ABOUT), NO, NO);
    CGFloat wz = mac_btn_w(m, pt_nsstr(PT_ID_BTN_ZH), NO, NO);
    CGFloat we = mac_btn_w(m, pt_nsstr(PT_ID_BTN_EN), NO, NO);
    CGFloat foot = wa + wz + we + 2 * m->gap;
    if (foot > need) need = foot;
    CGFloat cap_min = 80 + 70 + 2 * m->pad;
    if (cap_min > need) need = cap_min;
    m->main_w = need + 2 * m->pad;

    CGFloat y = m->pad;
    for (int i = 0; i < 4; i++) {
        m->rows[i] = mac_box(m->pad, y, m->main_w - 2 * m->pad, m->row_h);
        y += m->row_h + m->gap;
    }
    CGFloat avail = m->main_w - 2 * m->pad - 2 * m->gap;
    CGFloat total = w1 + w2 + w3;
    if (total > avail) {
        w1 = w1 * avail / total;
        w2 = w2 * avail / total;
        w3 = avail - w1 - w2;
    } else {
        CGFloat extra = (avail - total) / 3;
        w1 += extra; w2 += extra; w3 = avail - w1 - w2;
    }
    m->bDefault = mac_box(m->pad, y, w1, m->item_h);
    m->bOk = mac_box(m->pad + w1 + m->gap, y, w2, m->item_h);
    m->bCancel = mac_box(m->bOk.origin.x + w2 + m->gap, y, w3, m->item_h);
    y += m->item_h + m->gap;
    CGFloat foot_x = (m->main_w - foot) / 2;
    m->bZh = mac_box(foot_x, y, wz, m->item_h);
    m->bEn = mac_box(foot_x + wz + m->gap, y, we, m->item_h);
    m->bAbout = mac_box(m->bEn.origin.x + we + m->gap, y, wa, m->item_h);
    m->main_h = y + m->item_h + m->pad;

    CGFloat m2w = 0;
    if (g_openRow >= 0) {
        int n = mac_menu2_count(g_openRow);
        for (int k = 0; k < n; k++) {
            NSString *label = [NSString stringWithFormat:@"%@%@",
                mac_menu2_text(g_openRow, k),
                mac_menu2_child(g_openRow, k) ? @" ▸" : @""];
            CGFloat w = mac_btn_w(m, label,
                g_openRow == 1 && k < PRESET_COUNT, mac_menu2_child(g_openRow, k));
            if (w > m2w) m2w = w;
        }
        m->menu2_h = 2 * m->pad + n * m->item_h + (n - 1) * m->gap
                     + (g_openRow == 3 ? m->gap + 2 : 0);
    } else m->menu2_h = 0;
    m->menu2_w = m2w + 2 * m->pad;

    CGFloat m3w = 0;
    if (g_thirdKind == 0) {
        m3w = m->edit_w + m->gap + mac_btn_w(m, pt_nsstr(PT_ID_CONFIRM_NUM), NO, NO);
    } else {
        int n = mac_menu3_count();
        for (int k = 0; k < n; k++) {
            CGFloat w = mac_btn_w(m, mac_menu3_text(k), NO, NO);
            if (w > m3w) m3w = w;
        }
    }
    m->menu3_w = m3w + 2 * m->pad;
    int n3 = mac_menu3_count();
    m->menu3_h = 2 * m->pad + n3 * m->item_h + (n3 - 1) * m->gap;
}

static NSRect mac_menu2_item(const MacUi *m, int k)
{
    return mac_box(m->pad, m->pad + k * (m->item_h + m->gap),
                   m->menu2_w - 2 * m->pad, m->item_h);
}

static NSRect mac_menu3_item(const MacUi *m, int k)
{
    NSRect b = mac_box(m->pad, m->pad + k * (m->item_h + m->gap),
                       m->menu3_w - 2 * m->pad, m->item_h);
    if (g_thirdKind == 0 && k == 0) {
        CGFloat cw = mac_btn_w(m, pt_nsstr(PT_ID_CONFIRM_NUM), NO, NO);
        b.origin.x = m->menu3_w - m->pad - cw;
        b.size.width = cw;
    }
    return b;
}

static void mac_draw_btn(NSRect r, NSString *text, BOOL sel,
                         const unsigned char *fgOnly, const MacUi *m)
{
    [[NSColor colorWithCalibratedRed:(sel ? 0.13 : 0.95)
                               green:(sel ? 0.38 : 0.95)
                                blue:(sel ? 0.78 : 0.95) alpha:1.0] setFill];
    NSRectFill(r);
    [[NSColor colorWithCalibratedWhite:0.6 alpha:1.0] setStroke];
    NSFrameRect(r);
    CGFloat tx = NSMinX(r) + m->pad;
    if (fgOnly) {
        NSRect sw = NSMakeRect(tx, NSMinY(r) + m->gap,
                               m->swatch_w, NSHeight(r) - 2 * m->gap);
        [color_from_bytes(fgOnly) setFill];
        NSRectFill(sw);
        [[NSColor colorWithCalibratedWhite:0.4 alpha:1.0] setStroke];
        NSFrameRect(sw);
        tx += m->swatch_w + m->swatch_gap;
    }
    NSDictionary *attrs = @{
        NSForegroundColorAttributeName: sel ? [NSColor whiteColor] : [NSColor darkGrayColor],
        NSFontAttributeName: [NSFont systemFontOfSize:UI_FONT_PT]
    };
    NSSize s = [text sizeWithAttributes:attrs];
    [text drawAtPoint:NSMakePoint(tx, NSMidY(r) - s.height / 2.0) withAttributes:attrs];
}

static void mac_close_menus(SettingsView *view)
{
    g_openRow = -1;
    g_openLevel = 0;
    mac_metrics(&g_ui);
    [g_menu2 orderOut:nil];
    [g_menu3 orderOut:nil];
    [g_numField setHidden:YES];
    [view setNeedsDisplay:YES];
}

static void mac_show_menu2(SettingsView *view, int row)
{
    g_openRow = row;
    g_openLevel = 1;
    mac_metrics(&g_ui);
    [g_menu3 orderOut:nil];
    [g_numField setHidden:YES];
    NSRect mainFrame = [[view window] frame];
    NSRect rowScreen = [[view window] convertRectToScreen:
                        [view convertRect:g_ui.rows[row] toView:nil]];
    NSRect r2 = mac_box(NSMaxX(mainFrame) - 2,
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
    mac_metrics(&g_ui);
    NSRect r2 = [g_menu2 frame];
    NSRect ib = mac_menu2_item(&g_ui, item);
    NSRect r3 = mac_box(NSMaxX(r2) - 2, NSMaxY(r2) - ib.origin.y - g_ui.menu3_h,
                        g_ui.menu3_w, g_ui.menu3_h);
    [g_menu3 setFrame:r3 display:YES];
    [g_menu3 orderFront:nil];
    if (g_thirdKind == 0) {
        NSRect eb = mac_menu3_item(&g_ui, 0);
        [g_numField setHidden:NO];
        [g_numField setFrame:NSMakeRect(g_ui.pad, eb.origin.y,
                                        g_ui.edit_w, g_ui.item_h)];
        [g_numField setStringValue:[NSString stringWithFormat:@"%d",
            g_openRow == 0 ? g_draft.duration_min : g_draft.opacity]];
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
        int n = mac_menu2_count(g_openRow);
        for (int k = 0; k < n; k++) {
            NSRect b = mac_menu2_item(&g_ui, k);
            NSString *label = [NSString stringWithFormat:@"%@%@",
                mac_menu2_text(g_openRow, k),
                mac_menu2_child(g_openRow, k) ? @" ▸" : @""];
            BOOL sel = (mac_menu2_child(g_openRow, k) && g_openLevel == 2)
                       || mac_menu2_selected(g_openRow, k);
            mac_draw_btn(b, label, sel,
                         g_openRow == 1 && k < PRESET_COUNT ? pt_presets()[k].fg : NULL, &g_ui);
            if (g_openRow == 3 && k == 2) {
                NSRect sep = NSMakeRect(NSMinX(b) + g_ui.gap, NSMaxY(b) + 1,
                                        NSWidth(b) - 2 * g_ui.gap, 1);
                [[NSColor colorWithCalibratedWhite:0.75 alpha:1.0] setFill];
                NSRectFill(sep);
            }
        }
    } else {
        if (g_openLevel != 2) return;
        int n = mac_menu3_count();
        for (int k = 0; k < n; k++) {
            NSRect b = mac_menu3_item(&g_ui, k);
            if (g_thirdKind == 0 && k == 0) mac_draw_btn(b, pt_nsstr(PT_ID_CONFIRM_NUM), NO, NULL, &g_ui);
            else mac_draw_btn(b, mac_menu3_text(k),
                    (g_thirdKind == 1 && k == 0 && g_draft.transparent_bg)
                    || (g_thirdKind == 2 && g_draft.sound_on == (k == 0)), NULL, &g_ui);
        }
    }
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    SettingsView *sv = (SettingsView *)[[self window] delegate];
    if (self.level == 2) {
        if (g_openRow < 0) return;
        int n = mac_menu2_count(g_openRow);
        for (int k = 0; k < n; k++) {
            if (!mac_hit(mac_menu2_item(&g_ui, k), p)) continue;
            if (mac_menu2_child(g_openRow, k)) {
                g_thirdKind = (g_openRow == 3) ? 2 : (g_openRow == 1 ? 1 : 0);
                mac_show_menu3(k);
            } else {
                int val = pt_menu2_value(g_openRow, k);
                if (g_openRow == 0) g_draft.duration_min = val;
                else if (g_openRow == 1) {
                    g_draft.transparent_bg = true;
                    memcpy(g_draft.fg, pt_presets()[k].fg, 3);
                } else if (g_openRow == 2) g_draft.opacity = val;
                else g_draft.end_action = (EndAction)k;
                mac_close_menus(sv);
            }
            return;
        }
    } else {
        if (g_openLevel != 2) return;
        int n = mac_menu3_count();
        for (int k = 0; k < n; k++) {
            if (!mac_hit(mac_menu3_item(&g_ui, k), p)) continue;
            if (g_thirdKind == 0) {
                int v = 0;
                if (!mac_parse_int(g_numField, &v)) { NSBeep(); return; }
                if (g_openRow == 0) {
                    if (v < PT_DURATION_MIN || v > PT_DURATION_MAX) { NSBeep(); return; }
                    g_draft.duration_min = v;
                } else {
                    if (v < PT_OPACITY_MIN || v > PT_OPACITY_MAX) { NSBeep(); return; }
                    g_draft.opacity = v;
                }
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
                g_draft.sound_on = (k == 0);
                mac_close_menus(sv);
            }
            return;
        }
    }
}

- (void)pickBg:(id)sender
{
    bytes_from_color([(NSColorPanel *)sender color], g_draft.bg);
    g_draft.transparent_bg = false;
    [self setNeedsDisplay:YES];
}

- (void)pickFg:(id)sender
{
    bytes_from_color([(NSColorPanel *)sender color], g_draft.fg);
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
    for (int i = 0; i < 4; i++) {
        mac_draw_btn(g_ui.rows[i], mac_row_line(i), g_openRow == i, NULL, &g_ui);
    }
    mac_draw_btn(g_ui.bDefault, pt_nsstr(PT_ID_BTN_DEFAULT), NO, NULL, &g_ui);
    mac_draw_btn(g_ui.bOk, pt_nsstr(PT_ID_BTN_OK), YES, NULL, &g_ui);
    mac_draw_btn(g_ui.bCancel, pt_nsstr(PT_ID_BTN_EXIT), NO, NULL, &g_ui);
    mac_draw_btn(g_ui.bAbout, pt_nsstr(PT_ID_BTN_ABOUT), NO, NULL, &g_ui);
    mac_draw_btn(g_ui.bZh, pt_nsstr(PT_ID_BTN_ZH), pt_lang() == PT_LANG_ZH, NULL, &g_ui);
    mac_draw_btn(g_ui.bEn, pt_nsstr(PT_ID_BTN_EN), pt_lang() == PT_LANG_EN, NULL, &g_ui);
}

- (void)applyLang:(PtLang)lang
{
    pt_set_lang(lang);
    mac_close_menus(self);
    mac_metrics(&g_ui);
    [g_settingsWindow setContentSize:NSMakeSize(g_ui.main_w, g_ui.main_h)];
    [self setFrame:NSMakeRect(0, 0, g_ui.main_w, g_ui.main_h)];
    [g_settingsWindow setTitle:mac_fmt(PT_ID_APP_TITLE_FMT,
        [NSString stringWithUTF8String:PPTCOUNTDOWN_VERSION_STRING], nil)];
    [self setNeedsDisplay:YES];
    [g_menu2.contentView setNeedsDisplay:YES];
    [g_menu3.contentView setNeedsDisplay:YES];
}

- (BOOL)control:(NSControl *)control textShouldBeginEditing:(NSText *)fieldEditor
{
    if (control == g_numField && [fieldEditor isKindOfClass:[NSTextView class]]) {
        [(NSTextView *)fieldEditor setDelegate:self];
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
    if (!mac_parse_int(g_numField, &v)) { NSBeep(); return; }
    if (g_openRow == 0) {
        if (v < PT_DURATION_MIN || v > PT_DURATION_MAX) { NSBeep(); return; }
        g_draft.duration_min = v;
    } else {
        if (v < PT_OPACITY_MIN || v > PT_OPACITY_MAX) { NSBeep(); return; }
        g_draft.opacity = v;
    }
    mac_close_menus(self);
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    if (mac_hit(g_ui.bDefault, p)) { settings_defaults(&g_draft); mac_close_menus(self); return; }
    if (mac_hit(g_ui.bAbout, p)) { mac_show_about(); return; }
    if (mac_hit(g_ui.bZh, p)) { [self applyLang:PT_LANG_ZH]; return; }
    if (mac_hit(g_ui.bEn, p)) { [self applyLang:PT_LANG_EN]; return; }
    if (mac_hit(g_ui.bOk, p)) { self.modalOK = YES; self.done = YES; return; }
    if (mac_hit(g_ui.bCancel, p)) { self.modalQuit = YES; self.done = YES; return; }
    for (int i = 0; i < 4; i++) {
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
    mac_metrics(&g_ui);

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
    [g_numField setFont:[NSFont systemFontOfSize:UI_FONT_PT]];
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
                [view mouseDown:ev];
                continue;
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
    remove_temp();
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
            write_temp(&g_timer.settings);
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
        [alert runModal];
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

void platform_beep(void)
{
    NSBeep();
}

void platform_exit_slideshow(void)
{
    if (g_exitScript) {
        NSDictionary *error = nil;
        if ([g_exitScript executeAndReturnError:&error]) return;
    }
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
        /* 放映窗口名含「幻灯片放映 / Slide Show」，或完整铺满某一屏；
         * 普通编辑窗口即使最大化也不应仅凭 80% 占比被判为放映。 */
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

@interface AppDelegate : NSObject <NSApplicationDelegate>
@end

@implementation AppDelegate

- (void)createPanels
{
    g_panels = [NSMutableArray array];
    NSArray<NSScreen *> *screens = [NSScreen screens];
    int count = (int)MIN(2, (int)screens.count);
    for (int i = 0; i < count; i++) {
        NSScreen *screen = screens[i];
        NSRect sf = [screen frame];
        NSPanel *panel = [[NSPanel alloc]
            initWithContentRect:NSMakeRect(0, 0, g_panelWidth, kPanelHeight)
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
            NSMakeRect(0, 0, g_panelWidth, kPanelHeight)]];
        CGFloat x = NSMaxX(sf) - g_rightMargin - g_panelWidth;
        CGFloat y = NSMaxY(sf) - g_topMargin - kPanelHeight;
        [panel setFrameOrigin:NSMakePoint(x, y)];
        [panel orderFrontRegardless];
        [g_panels addObject:panel];
    }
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

    settings_defaults(&g_settings);
    SettingsController *sc = [[SettingsController alloc] init];
    if (![sc run]) {
        mac_cleanup();
        [NSApp terminate:nil];
        return;
    }

    core_init(&g_timer, &g_settings);
    core_start(&g_timer, &g_settings);
    write_temp(&g_timer.settings);
    beepseq_clear(&g_beepseq);

    g_panelWidth = panel_width();
    [self createPanels];
    register_hotkeys();

    g_pollTimer = [NSTimer scheduledTimerWithTimeInterval:0.1
                                                   target:self
                                                 selector:@selector(poll:)
                                                 userInfo:nil
                                                  repeats:YES];
    g_blinkTimer = [NSTimer scheduledTimerWithTimeInterval:0.5
                                                    target:self
                                                  selector:@selector(blink:)
                                                  userInfo:nil
                                                   repeats:YES];

    [[[NSWorkspace sharedWorkspace] notificationCenter]
        addObserverForName:NSWorkspaceDidTerminateApplicationNotification
                    object:nil
                     queue:nil
                usingBlock:^(NSNotification *note) {
                    NSRunningApplication *app = note.userInfo[@"NSWorkspaceApplicationKey"];
                    if (g_sawPresenter &&
                        [app.bundleIdentifier isEqualToString:@"com.microsoft.Powerpoint"]) {
                        mac_quit();
                    }
                }];
}

- (void)poll:(NSTimer *)timer
{
    (void)timer;
    NSRunningApplication *front = [[NSWorkspace sharedWorkspace] frontmostApplication];
    BOOL foreground = [front.bundleIdentifier isEqualToString:@"com.microsoft.Powerpoint"];
    BOOL byWindow = foreground && powerpoint_fullscreen_window();
    BOOL scriptOK = NO;
    BOOL byScript = NO;
    if (foreground) {
        NSDictionary *error = nil;
        NSAppleEventDescriptor *result = [g_stateScript executeAndReturnError:&error];
        if (result) {
            scriptOK = YES;
            byScript = [[[result stringValue] lowercaseString] isEqualToString:@"true"];
        }
    }
    /* AppleScript 能明确读出放映状态就以它为准，窗口检测仅作脚本失败时的兜底 */
    BOOL running = scriptOK ? byScript : byWindow;
    g_slideshowRunning = running;
    if (running) g_sawPresenter = YES;

    if (core_tick(&g_timer, running, foreground)) {
        beepseq_start(&g_beepseq, g_timer.settings.sound_on);
    }
    beepseq_poll(&g_beepseq);

    OverlaySig sig;
    memset(&sig, 0, sizeof(sig));
    core_format(&g_timer, sig.text, sizeof(sig.text));
    sig.opacity = g_timer.settings.opacity;
    sig.transparent = g_timer.settings.transparent_bg;
    sig.blink_active = g_blinkActive;
    memcpy(sig.fg, g_timer.settings.fg, 3);
    memcpy(sig.bg, g_timer.settings.bg, 3);

    BOOL first = !g_sig_valid;
    BOOL alpha_changed = first || sig.opacity != g_last_sig.opacity;
    BOOL redraw = first || memcmp(&sig, &g_last_sig, sizeof(sig)) != 0;
    if (alpha_changed || redraw) {
        g_last_sig = sig;
        g_sig_valid = YES;
        for (NSPanel *panel in g_panels) {
            if (alpha_changed) [panel setAlphaValue:sig.opacity / 100.0];
            if (redraw) [panel.contentView setNeedsDisplay:YES];
        }
    }
}

- (void)blink:(NSTimer *)timer
{
    (void)timer;
    BOOL active = (g_timer.state == ST_BLINK && g_slideshowRunning);
    BOOL changed = (active != g_blinkActive);
    g_blinkActive = active;
    BOOL show = YES;
    if (active) {
        g_blinkOn = !g_blinkOn;
        show = g_blinkOn;
    }
    if (!changed && !active) return;
    for (NSPanel *panel in g_panels) {
        if (show) [panel orderFrontRegardless];
        else [panel orderOut:nil];
        if (show) [panel.contentView setNeedsDisplay:YES];
    }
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
