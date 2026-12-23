#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WINVER
#define WINVER 0x0600
#endif
#define WIN32_LEAN_AND_MEAN

#include "core.h"
#include "version.h"

#include "ui.h"

#include <windows.h>
#include <objbase.h>
#include <commdlg.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

static int pt_wcsicmp(const wchar_t *a, const wchar_t *b)
{
    while (*a && *b) {
        wchar_t ca = (wchar_t)towlower(*a);
        wchar_t cb = (wchar_t)towlower(*b);
        if (ca != cb) return (int)ca - (int)cb;
        a++;
        b++;
    }
    return (int)*a - (int)*b;
}

static int pt_wtoi(const wchar_t *s)
{
    int value = 0;
    int negative = 0;
    if (*s == L'-') { negative = 1; s++; }
    while (*s >= L'0' && *s <= L'9') {
        value = value * 10 + (*s - L'0');
        if (value > 100000) return negative ? -100000 : 100000;
        s++;
    }
    return negative ? -value : value;
}

#define IDM_SETTINGS      2001
#define IDM_RESET         2002
#define IDM_EXIT          2003

#define OVERLAY_H         72
static int g_overlay_w = 200;
#define OVERLAY_KEY       RGB(2, 3, 4)

#define PRESET_COUNT PT_PRESET_COUNT

static HINSTANCE g_hinst;
static TimerCore g_timer;
static Settings g_settings;
static BeepSeq g_beepseq;
static HWND g_hwnd[2];
static int g_hwnd_count;
static int g_right_margin = 8;
static int g_top_margin = 8;
static BOOL g_running = TRUE;
static BOOL g_dragging = FALSE;
static POINT g_drag_start;
static POINT g_win_start;
static IDispatch *g_ppt_app;
static IDispatch *g_wps_app;
static BOOL g_saw_presenter = FALSE;
static HWND g_slideshow_hwnd;
static BOOL g_blink_on = TRUE;
static BOOL g_blink_active = FALSE;

typedef struct {
    char text[32];
    int opacity;
    BOOL transparent;
    BOOL blink_active;
    BOOL show;
    unsigned char fg[3];
    unsigned char bg[3];
} OverlaySig;

static OverlaySig g_last_sig;
static BOOL g_sig_valid = FALSE;

static void win_cleanup(void);
static void show_about(HWND parent);
static BOOL show_settings(void);

static COLORREF rgbref(const unsigned char c[3])
{
    return RGB(c[0], c[1], c[2]);
}

static void bytes_from_colorref(COLORREF c, unsigned char out[3])
{
    out[0] = (unsigned char)GetRValue(c);
    out[1] = (unsigned char)GetGValue(c);
    out[2] = (unsigned char)GetBValue(c);
}

static void temp_path(wchar_t *buf, size_t len)
{
    wchar_t dir[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    if (n == 0 || n >= MAX_PATH) { buf[0] = 0; return; }
    swprintf(buf, len, L"%spptcountdown_%lu.ini", dir, (unsigned long)GetCurrentProcessId());
}

static void write_temp(const Settings *s)
{
    wchar_t path[MAX_PATH];
    temp_path(path, MAX_PATH);
    if (path[0] == 0) return;
    FILE *f = _wfopen(path, L"w");
    if (!f) return;
    fwprintf(f, L"duration=%d\n", s->duration_min);
    fwprintf(f, L"bg=%d,%d,%d\n", s->bg[0], s->bg[1], s->bg[2]);
    fwprintf(f, L"fg=%d,%d,%d\n", s->fg[0], s->fg[1], s->fg[2]);
    fwprintf(f, L"transparent=%d\n", s->transparent_bg ? 1 : 0);
    fwprintf(f, L"opacity=%d\n", s->opacity);
    fwprintf(f, L"action=%d\n", (int)s->end_action);
    fwprintf(f, L"sound=%d\n", s->sound_on ? 1 : 0);
    fclose(f);
}

static void remove_temp(void)
{
    wchar_t path[MAX_PATH];
    temp_path(path, MAX_PATH);
    if (path[0] != 0) _wremove(path);
}

static BOOL process_name_is(DWORD pid, const wchar_t *target)
{
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return FALSE;
    wchar_t path[MAX_PATH];
    DWORD len = MAX_PATH;
    BOOL ok = QueryFullProcessImageNameW(h, 0, path, &len);
    CloseHandle(h);
    if (!ok) return FALSE;
    const wchar_t *name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    return pt_wcsicmp(name, target) == 0;
}

static BOOL pid_is_presenter(DWORD pid)
{
    return process_name_is(pid, L"POWERPNT.EXE") ||
           process_name_is(pid, L"WPP.EXE") ||
           process_name_is(pid, L"WPS.EXE");
}

static DWORD foreground_pid(void)
{
    HWND hw = GetForegroundWindow();
    DWORD pid = 0;
    if (hw) GetWindowThreadProcessId(hw, &pid);
    return pid;
}

static BOOL foreground_is_presenter(void)
{
    return pid_is_presenter(foreground_pid());
}

static BOOL foreground_is_wpp(void)
{
    DWORD pid = foreground_pid();
    return process_name_is(pid, L"WPP.EXE") || process_name_is(pid, L"WPS.EXE");
}

static BOOL presenter_process_exists(void)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return FALSE;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);
    BOOL found = FALSE;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pid_is_presenter(pe.th32ProcessID)) {
                found = TRUE;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static HRESULT get_prop(IDispatch *obj, const wchar_t *name, VARIANT *out)
{
    LPOLESTR n = (LPOLESTR)name;
    DISPID dispid;
    HRESULT hr = obj->lpVtbl->GetIDsOfNames(obj, &IID_NULL, &n, 1,
                                            LOCALE_USER_DEFAULT, &dispid);
    if (FAILED(hr)) return hr;
    DISPPARAMS dp;
    memset(&dp, 0, sizeof(dp));
    return obj->lpVtbl->Invoke(obj, dispid, &IID_NULL, LOCALE_USER_DEFAULT,
                               DISPATCH_PROPERTYGET, &dp, out, NULL, NULL);
}

static HRESULT get_item(IDispatch *obj, int index, VARIANT *out)
{
    LPOLESTR n = L"Item";
    DISPID dispid;
    HRESULT hr = obj->lpVtbl->GetIDsOfNames(obj, &IID_NULL, &n, 1,
                                            LOCALE_USER_DEFAULT, &dispid);
    if (FAILED(hr)) return hr;
    VARIANTARG args[1];
    VariantInit(&args[0]);
    args[0].vt = VT_I4;
    args[0].lVal = index;
    DISPPARAMS dp;
    memset(&dp, 0, sizeof(dp));
    dp.rgvarg = args;
    dp.cArgs = 1;
    return obj->lpVtbl->Invoke(obj, dispid, &IID_NULL, LOCALE_USER_DEFAULT,
                               DISPATCH_METHOD | DISPATCH_PROPERTYGET, &dp, out, NULL, NULL);
}

static HRESULT call_method0(IDispatch *obj, const wchar_t *name)
{
    LPOLESTR n = (LPOLESTR)name;
    DISPID dispid;
    HRESULT hr = obj->lpVtbl->GetIDsOfNames(obj, &IID_NULL, &n, 1,
                                            LOCALE_USER_DEFAULT, &dispid);
    if (FAILED(hr)) return hr;
    DISPPARAMS dp;
    memset(&dp, 0, sizeof(dp));
    VARIANT result;
    VariantInit(&result);
    hr = obj->lpVtbl->Invoke(obj, dispid, &IID_NULL, LOCALE_USER_DEFAULT,
                             DISPATCH_METHOD, &dp, &result, NULL, NULL);
    VariantClear(&result);
    return hr;
}

static void safe_release(IDispatch **p)
{
    if (*p) {
        (*p)->lpVtbl->Release(*p);
        *p = NULL;
    }
}

static IDispatch *connect_app(void)
{
    CLSID clsid;
    IDispatch *d = NULL;
    if (g_ppt_app) return g_ppt_app;
    if (g_wps_app) return g_wps_app;

    if (SUCCEEDED(CLSIDFromProgID(L"PowerPoint.Application", &clsid))) {
        if (SUCCEEDED(GetActiveObject(&clsid, NULL, (IUnknown **)&d))) {
            g_ppt_app = d;
            return d;
        }
        safe_release(&d);
    }

    if (foreground_is_wpp()) {
        const wchar_t *ids[] = { L"Kwpp.Application", L"Wpp.Application", L"WPS.Application" };
        for (int i = 0; i < (int)(sizeof(ids)/sizeof(ids[0])); i++) {
            if (SUCCEEDED(CLSIDFromProgID(ids[i], &clsid))) {
                if (SUCCEEDED(GetActiveObject(&clsid, NULL, (IUnknown **)&d))) {
                    g_wps_app = d;
                    return d;
                }
                safe_release(&d);
                if (SUCCEEDED(CoCreateInstance(&clsid, NULL, CLSCTX_LOCAL_SERVER,
                                               &IID_IDispatch, (void **)&d))) {
                    g_wps_app = d;
                    return d;
                }
                safe_release(&d);
            }
        }
    }
    return NULL;
}

static IDispatch *slideshow_view(IDispatch *app)
{
    VARIANT vw, v1, vv;
    VariantInit(&vw); VariantInit(&v1); VariantInit(&vv);
    IDispatch *view = NULL;
    if (FAILED(get_prop(app, L"SlideShowWindows", &vw)) || vw.vt != VT_DISPATCH) goto done;
    if (FAILED(get_item(vw.pdispVal, 1, &v1)) || v1.vt != VT_DISPATCH) goto done;
    if (FAILED(get_prop(v1.pdispVal, L"View", &vv)) || vv.vt != VT_DISPATCH) goto done;
    view = vv.pdispVal;
    if (view) view->lpVtbl->AddRef(view);
done:
    VariantClear(&vw); VariantClear(&v1); VariantClear(&vv);
    return view;
}

static BOOL com_slideshow_running(IDispatch *app)
{
    IDispatch *view = slideshow_view(app);
    if (!view) return FALSE;
    VARIANT vs;
    VariantInit(&vs);
    BOOL running = FALSE;
    if (SUCCEEDED(get_prop(view, L"State", &vs))) {
        if (vs.vt == VT_I4 && vs.lVal == 1) running = TRUE;
        else if (vs.vt == VT_I2 && vs.iVal == 1) running = TRUE;
        else if (vs.vt == VT_UI4 && vs.ulVal == 1) running = TRUE;
    }
    VariantClear(&vs);
    safe_release(&view);
    return running;
}

static BOOL wcsistr_ci(const wchar_t *hay, const wchar_t *needle)
{
    size_t n = wcslen(needle);
    for (const wchar_t *p = hay; *p; p++) {
        size_t i = 0;
        while (i < n && towlower(p[i]) == towlower(needle[i])) i++;
        if (i == n) return TRUE;
    }
    return FALSE;
}

static BOOL window_is_slideshow(HWND hw)
{
    if (!IsWindowVisible(hw)) return FALSE;
    wchar_t cls[64];
    GetClassNameW(hw, cls, 64);
    if (wcsistr_ci(cls, L"SlideShow")) return TRUE;

    LONG style = GetWindowLongW(hw, GWL_STYLE);
    if (!(style & WS_POPUP)) return FALSE;
    if (style & (WS_CAPTION | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_THICKFRAME)) return FALSE;

    RECT rc;
    if (!GetWindowRect(hw, &rc)) return FALSE;
    HMONITOR mon = MonitorFromWindow(hw, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int mw = mi.rcMonitor.right - mi.rcMonitor.left;
    int mh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    if (w >= mw * 8 / 10 && h >= mh * 8 / 10) return TRUE;

    wchar_t title[128];
    if (GetWindowTextW(hw, title, 128) > 0) {
        if (wcsstr(title, L"幻灯片放映") || wcsstr(title, L"Slide Show")) return TRUE;
    }
    return FALSE;
}

static BOOL CALLBACK slideshow_enum(HWND hw, LPARAM lp)
{
    (void)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hw, &pid);
    if (!pid_is_presenter(pid)) return TRUE;
    if (window_is_slideshow(hw)) {
        g_slideshow_hwnd = hw;
        return FALSE;
    }
    return TRUE;
}

static BOOL window_slideshow_running(void)
{
    g_slideshow_hwnd = NULL;
    EnumWindows(slideshow_enum, 0);
    return g_slideshow_hwnd != NULL;
}

void platform_beep(void)
{
    MessageBeep(MB_ICONEXCLAMATION);
}

void platform_exit_slideshow(void)
{
    IDispatch *app = connect_app();
    if (app) {
        IDispatch *view = slideshow_view(app);
        if (view) {
            call_method0(view, L"Exit");
            view->lpVtbl->Release(view);
            return;
        }
    }
    if (g_slideshow_hwnd) {
        PostMessageW(g_slideshow_hwnd, WM_KEYDOWN, VK_ESCAPE, 0);
        PostMessageW(g_slideshow_hwnd, WM_KEYUP, VK_ESCAPE, 0);
    }
}

static int overlay_width(void)
{
    HDC dc = GetDC(NULL);
    HFONT font = CreateFontW(-OVERLAY_H, 0, 0, 0, FW_BOLD, 0, 0, 0,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                             FIXED_PITCH | FF_MODERN, L"Consolas");
    HFONT old = (HFONT)SelectObject(dc, font);
    SIZE sz;
    /* 取可能出现的最长时间串，含 4 小时与负数下限 */
    GetTextExtentPoint32W(dc, L"4:00:00", 7, &sz);
    SelectObject(dc, old);
    DeleteObject(font);
    ReleaseDC(NULL, dc);
    return (int)sz.cx + 12;
}

static void place_overlays(void)
{
    for (int i = 0; i < g_hwnd_count; i++) {
        HMONITOR m = MonitorFromWindow(g_hwnd[i], MONITOR_DEFAULTTONEAREST);
        MONITORINFO info;
        info.cbSize = sizeof(info);
        GetMonitorInfoW(m, &info);
        int x = info.rcMonitor.right - g_right_margin - g_overlay_w;
        int y = info.rcMonitor.top + g_top_margin;
        SetWindowPos(g_hwnd[i], HWND_TOPMOST, x, y, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

static void sync_margins(HWND hwnd, int new_x, int new_y)
{
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    RECT rc = mi.rcMonitor;
    int min_x = rc.left + 4;
    int max_x = rc.right - 4 - g_overlay_w;
    int min_y = rc.top + 4;
    int max_y = rc.bottom - 4 - OVERLAY_H;
    if (new_x < min_x) new_x = min_x;
    if (new_x > max_x) new_x = max_x;
    if (new_y < min_y) new_y = min_y;
    if (new_y > max_y) new_y = max_y;
    g_right_margin = rc.right - (new_x + g_overlay_w);
    g_top_margin = new_y - rc.top;
    place_overlays();
}

static void snap_top(void)
{
    g_top_margin = 8;
    place_overlays();
}

static void show_about(HWND parent)
{
    wchar_t text[256];
    swprintf(text, 256, pt_wstr(PT_ID_ABOUT_BODY_FMT),
             PPTCOUNTDOWN_VERSION_WIDE, PPTCOUNTDOWN_COPYRIGHT_WIDE);
    MessageBoxW(parent, text, pt_wstr(PT_ID_ABOUT_TITLE), MB_OK | MB_ICONINFORMATION);
}

static LRESULT CALLBACK overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        BOOL blink = g_blink_active;
        BOOL transparent = g_timer.settings.transparent_bg && !blink;
        COLORREF fg = blink ? RGB(255, 255, 255) : rgbref(g_timer.settings.fg);
        COLORREF bg = transparent ? OVERLAY_KEY : rgbref(g_timer.settings.bg);

        char buf[32];
        core_format(&g_timer, buf, sizeof(buf));
        wchar_t wbuf[32];
        MultiByteToWideChar(CP_ACP, 0, buf, -1, wbuf, 32);
        int h = rc.bottom - rc.top;
        if (h < 8) h = 8;
        /* Consolas 等宽字体：数字宽度恒定，计时过程不左右移动 */
        HFONT font = CreateFontW(-h, 0, 0, 0, FW_BOLD, 0, 0, 0,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
        HFONT old = (HFONT)SelectObject(dc, font);
        SIZE sz;
        GetTextExtentPoint32W(dc, wbuf, (int)wcslen(wbuf), &sz);
        int tx = (rc.left + rc.right - (int)sz.cx) / 2;
        int ty = (rc.top + rc.bottom - (int)sz.cy) / 2;
        if (tx < 2) tx = 2;
        if (ty < 2) ty = 2;

        if (blink) {
            /* 闪烁红底只覆盖数字宽度 + 少量留白，其余保持键色透明 */
            HBRUSH key = CreateSolidBrush(OVERLAY_KEY);
            FillRect(dc, &rc, key);
            DeleteObject(key);
            RECT banner = { tx - 8, rc.top, tx + (int)sz.cx + 8, rc.bottom };
            if (banner.left < rc.left) banner.left = rc.left;
            if (banner.right > rc.right) banner.right = rc.right;
            HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
            FillRect(dc, &banner, red);
            DeleteObject(red);
        } else {
            HBRUSH brush = CreateSolidBrush(bg);
            FillRect(dc, &rc, brush);
            DeleteObject(brush);
        }

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, fg);
        if (transparent || blink) {
            if (transparent) {
                COLORREF outline = (GetRValue(fg) + GetGValue(fg) + GetBValue(fg)) > 380
                                   ? RGB(0, 0, 0) : RGB(255, 255, 255);
                SetTextColor(dc, outline);
                for (int ox = -2; ox <= 2; ox++) {
                    for (int oy = -2; oy <= 2; oy++) {
                        if (ox * ox + oy * oy > 4) continue;
                        TextOutW(dc, tx + ox, ty + oy, wbuf, (int)wcslen(wbuf));
                    }
                }
                SetTextColor(dc, fg);
            }
            TextOutW(dc, tx, ty, wbuf, (int)wcslen(wbuf));
        } else {
            DrawTextW(dc, wbuf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(dc, old);
        DeleteObject(font);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        g_dragging = TRUE;
        g_drag_start.x = (int)(short)LOWORD(lp);
        g_drag_start.y = (int)(short)HIWORD(lp);
        g_win_start.x = LOWORD(GetMessagePos());
        g_win_start.y = HIWORD(GetMessagePos());
        SetCapture(hwnd);
        return 0;
    case WM_MOUSEMOVE:
        if (g_dragging) {
            int dx = (int)(short)LOWORD(lp) - g_drag_start.x;
            int dy = (int)(short)HIWORD(lp) - g_drag_start.y;
            sync_margins(hwnd, g_win_start.x + dx, g_win_start.y + dy);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_dragging) {
            g_dragging = FALSE;
            ReleaseCapture();
            snap_top();
        }
        return 0;
    case WM_RBUTTONUP: {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, IDM_SETTINGS, pt_wstr(PT_ID_MENU_SETTINGS));
        AppendMenuW(menu, MF_STRING, IDM_RESET, pt_wstr(PT_ID_MENU_RESET));
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING, IDM_EXIT, pt_wstr(PT_ID_MENU_EXIT));
        POINT p;
        GetCursorPos(&p);
        SetForegroundWindow(hwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, hwnd, NULL);
        PostMessageW(hwnd, WM_NULL, 0, 0);
        DestroyMenu(menu);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDM_SETTINGS:
            if (show_settings()) {
                core_start(&g_timer, &g_settings);
                write_temp(&g_timer.settings);
            }
            return 0;
        case IDM_RESET:
            core_reset(&g_timer);
            return 0;
        case IDM_EXIT:
            g_running = FALSE;
            return 0;
        }
        return 0;
    case WM_DESTROY:
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

static BOOL CALLBACK monitor_enum(HMONITOR mon, HDC hdc, LPRECT rect, LPARAM data)
{
    (void)hdc; (void)rect; (void)data;
    if (g_hwnd_count >= 2) return TRUE;
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    HWND hw = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                              L"PPTCountdown", L"", WS_POPUP,
                              mi.rcMonitor.right - g_right_margin - g_overlay_w,
                              mi.rcMonitor.top + g_top_margin, g_overlay_w, OVERLAY_H,
                              NULL, NULL, g_hinst, NULL);
    if (hw) {
        SetLayeredWindowAttributes(hw,
            g_timer.settings.transparent_bg ? OVERLAY_KEY : 0,
            (BYTE)(g_timer.settings.opacity * 255 / 100),
            g_timer.settings.transparent_bg ? (LWA_COLORKEY | LWA_ALPHA) : LWA_ALPHA);
        SetWindowPos(hw, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        ShowWindow(hw, SW_SHOWNOACTIVATE);
        g_hwnd[g_hwnd_count++] = hw;
    }
    return TRUE;
}

static void create_overlays(void)
{
    EnumDisplayMonitors(NULL, NULL, monitor_enum, 0);
}

/* 逐级向右展开的设置界面：尺寸全部由字体度量与文本实测宽度推导 */
/* 字号由系统标题栏字体度量派生，见 ui_font_px_value() */
#define ID_EDIT       5001

typedef struct {
    int x, y, w, h;
} Box;

typedef struct {
    int pad;
    int gap;
    int item_h;
    int row_h;
    int swatch_w;
    int swatch_gap;
    int arrow_w;
    int edit_w;
    Box rows[4];
    Box b_default, b_about, b_zh, b_en, b_ok, b_cancel;
    int main_w, main_h;
    int menu2_w, menu2_h;
    int menu3_w, menu3_h;
} UiMetrics;

static UiMetrics g_ui;
static Settings g_draft;
static int g_openRow = -1;
static int g_openLevel = 0;
static int g_thirdKind = 0;
static BOOL g_modal_done = FALSE;
static BOOL g_modal_ok = FALSE;
static BOOL g_modal_quit = FALSE;
static HWND g_main_hwnd;
static HWND g_menu2_hwnd;
static HWND g_menu3_hwnd;
static HWND g_num_edit;

static BOOL in_box(Box b, int x, int y)
{
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

static const wchar_t *row_title(int row)
{
    return pt_wstr(pt_row_title(row));
}

static void row_value(int row, wchar_t *out, size_t len)
{
    char buf[128];
    pt_row_value(row, &g_draft, buf, sizeof(buf));
    MultiByteToWideChar(CP_UTF8, 0, buf, -1, out, (int)len);
    out[len - 1] = 0;
}

static int menu2_count(int row) { return pt_menu2_count(row); }
static const wchar_t *menu2_text(int row, int k) { return pt_wstr(pt_menu2_label(row, k)); }
static BOOL menu2_selected(int row, int k) { return pt_menu2_selected(row, k, &g_draft) ? TRUE : FALSE; }
static BOOL menu2_has_child(int row, int k) { return pt_menu2_has_child(row, k) ? TRUE : FALSE; }
static int menu3_count(void) { return pt_menu3_count(g_thirdKind); }
static const wchar_t *menu3_text(int k) { return pt_wstr(pt_menu3_label(g_thirdKind, k)); }

static int ui_font_px_value(void)
{
    NONCLIENTMETRICS ncm;
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    int px = 20;
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        int cap = ncm.lfCaptionFont.lfHeight;
        if (cap < 0) cap = -cap;
        /* 与标题栏"PPT倒计时"字号一致，不低于 20px */
        if (cap > px) px = cap;
    }
    return px;
}

static HFONT ui_font(void)
{
    return CreateFontW(-ui_font_px_value(), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
}

static int ui_text_w(const wchar_t *s)
{
    HDC dc = GetDC(NULL);
    HFONT f = ui_font();
    HFONT old = (HFONT)SelectObject(dc, f);
    SIZE sz;
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    SelectObject(dc, old);
    DeleteObject(f);
    ReleaseDC(NULL, dc);
    return sz.cx;
}

static int ui_btn_w(const UiMetrics *m, const wchar_t *s, BOOL swatch, BOOL arrow)
{
    int w = ui_text_w(s) + 2 * m->pad + 2;
    if (swatch) w += m->swatch_w + m->swatch_gap;
    if (arrow) w += m->arrow_w;
    return w;
}

static void ui_metrics(UiMetrics *m)
{
    m->pad = (ui_font_px_value() * 2) / 5;
    m->gap = (ui_font_px_value() * 1) / 5;
    if (m->gap < 2) m->gap = 2;
    m->item_h = ui_font_px_value() + 2 * m->gap + 2;
    m->row_h = m->item_h + m->gap / 2;
    m->swatch_w = (ui_font_px_value() * 17) / 20;
    m->swatch_gap = m->pad / 2;
    m->arrow_w = (ui_font_px_value() * 7) / 10;
    m->edit_w = ui_text_w(L"888") + 12; /* 最多 3 位数字 + 边框内留白 */

    wchar_t line[128];
    int need_w = 0;
    for (int i = 0; i < 4; i++) {
        wchar_t val[96];
        row_value(i, val, 96);
        swprintf(line, 128, pt_wstr(PT_ID_ROW_FMT), row_title(i), val);
        int rw = ui_btn_w(m, line, FALSE, FALSE);
        if (rw > need_w) need_w = rw;
    }
    int w1 = ui_btn_w(m, pt_wstr(PT_ID_BTN_DEFAULT), FALSE, FALSE);
    int w2 = ui_btn_w(m, pt_wstr(PT_ID_BTN_OK), FALSE, FALSE);
    int w3 = ui_btn_w(m, pt_wstr(PT_ID_BTN_EXIT), FALSE, FALSE);
    int bottom_need = w1 + w2 + w3 + 2 * m->gap;
    if (bottom_need > need_w) need_w = bottom_need;
    int aw = ui_btn_w(m, pt_wstr(PT_ID_BTN_ABOUT), FALSE, FALSE);
    int zw = ui_btn_w(m, pt_wstr(PT_ID_BTN_ZH), FALSE, FALSE);
    int ew = ui_btn_w(m, pt_wstr(PT_ID_BTN_EN), FALSE, FALSE);
    int foot_need = aw + zw + ew + 2 * m->gap;
    if (foot_need > need_w) need_w = foot_need;
    int cap_min = 80 + GetSystemMetrics(SM_CXSIZE) + 2 * m->pad;
    if (cap_min > need_w) need_w = cap_min;
    m->main_w = need_w + 2 * m->pad;

    int y = m->pad;
    for (int i = 0; i < 4; i++) {
        m->rows[i].x = m->pad;
        m->rows[i].y = y;
        m->rows[i].w = m->main_w - 2 * m->pad;
        m->rows[i].h = m->row_h;
        y += m->row_h + m->gap;
    }
    int avail = m->main_w - 2 * m->pad - 2 * m->gap;
    int total = w1 + w2 + w3;
    if (total > avail) {
        w1 = w1 * avail / total;
        w2 = w2 * avail / total;
        w3 = avail - w1 - w2;
    } else {
        int extra = (avail - total) / 3;
        w1 += extra; w2 += extra; w3 = avail - w1 - w2;
    }
    m->b_default.x = m->pad;
    m->b_default.y = y;
    m->b_default.w = w1;
    m->b_default.h = m->item_h;
    m->b_ok.x = m->pad + w1 + m->gap;
    m->b_ok.y = y;
    m->b_ok.w = w2;
    m->b_ok.h = m->item_h;
    m->b_cancel.x = m->b_ok.x + w2 + m->gap;
    m->b_cancel.y = y;
    m->b_cancel.w = w3;
    m->b_cancel.h = m->item_h;
    y += m->item_h + m->gap;
    int foot_x = (m->main_w - foot_need) / 2;
    m->b_zh.x = foot_x;
    m->b_zh.y = y;
    m->b_zh.w = zw;
    m->b_zh.h = m->item_h;
    m->b_en.x = m->b_zh.x + zw + m->gap;
    m->b_en.y = y;
    m->b_en.w = ew;
    m->b_en.h = m->item_h;
    m->b_about.x = m->b_en.x + ew + m->gap;
    m->b_about.y = y;
    m->b_about.w = aw;
    m->b_about.h = m->item_h;
    m->main_h = y + m->item_h + m->pad;

    int m2w = 0;
    if (g_openRow >= 0) {
        int n = menu2_count(g_openRow);
        for (int k = 0; k < n; k++) {
            wchar_t label[64];
            swprintf(label, 64, L"%s%s", menu2_text(g_openRow, k),
                     menu2_has_child(g_openRow, k) ? L" ▸" : L"");
            int iw = ui_btn_w(m, label, g_openRow == 1 && k < PRESET_COUNT,
                              menu2_has_child(g_openRow, k));
            if (iw > m2w) m2w = iw;
        }
        m->menu2_h = 2 * m->pad + n * m->item_h + (n - 1) * m->gap
                     + (g_openRow == 3 ? m->gap + 2 : 0);
    } else m->menu2_h = 0;
    m->menu2_w = m2w + 2 * m->pad;

    int m3w = 0;
    if (g_thirdKind == 0) {
        m3w = m->edit_w + m->gap + ui_btn_w(m, pt_wstr(PT_ID_CONFIRM_NUM), FALSE, FALSE);
    } else {
        int n = menu3_count();
        for (int k = 0; k < n; k++) {
            int iw = ui_btn_w(m, menu3_text(k), FALSE, FALSE);
            if (iw > m3w) m3w = iw;
        }
    }
    m->menu3_w = m3w + 2 * m->pad;
    m->menu3_h = 2 * m->pad + menu3_count() * m->item_h
                 + (menu3_count() - 1) * m->gap;
}

static Box ui_menu2_item(const UiMetrics *m, int k)
{
    Box b;
    b.x = m->pad;
    b.y = m->pad + k * (m->item_h + m->gap);
    b.w = m->menu2_w - 2 * m->pad;
    b.h = m->item_h;
    return b;
}

static Box ui_menu3_item(const UiMetrics *m, int k)
{
    Box b;
    b.x = m->pad;
    b.y = m->pad + k * (m->item_h + m->gap);
    b.w = m->menu3_w - 2 * m->pad;
    b.h = m->item_h;
    if (g_thirdKind == 0 && k == 0) {
        int cw = ui_btn_w(m, pt_wstr(PT_ID_CONFIRM_NUM), FALSE, FALSE);
        b.x = m->menu3_w - m->pad - cw;
        b.w = cw;
    }
    return b;
}

static void draw_btn(HDC dc, const UiMetrics *m, Box b, const wchar_t *text,
                     BOOL selected, const unsigned char *swatch_fg)
{
    RECT r = { b.x, b.y, b.x + b.w, b.y + b.h };
    HBRUSH br = CreateSolidBrush(selected ? RGB(32, 96, 200) : RGB(242, 242, 242));
    FillRect(dc, &r, br);
    DeleteObject(br);
    DrawEdge(dc, &r, selected ? BDR_SUNKENOUTER : BDR_RAISEDOUTER, BF_RECT);

    int tx = b.x + m->pad;
    if (swatch_fg) {
        int sy = b.y + m->gap;
        int sh = b.h - 2 * m->gap;
        RECT sw = { tx, sy, tx + m->swatch_w, sy + sh };
        HBRUSH sf = CreateSolidBrush(rgbref(swatch_fg));
        FillRect(dc, &sw, sf);
        DeleteObject(sf);
        DrawEdge(dc, &sw, BDR_RAISEDOUTER, BF_RECT);
        tx += m->swatch_w + m->swatch_gap;
    }
    r.left = tx;
    HFONT font = ui_font();
    HFONT old = (HFONT)SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, selected ? RGB(255, 255, 255) : RGB(20, 20, 20));
    DrawTextW(dc, text, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);
    DeleteObject(font);
}

static void close_menus(void)
{
    g_openRow = -1;
    g_openLevel = 0;
    if (g_menu2_hwnd) ShowWindow(g_menu2_hwnd, SW_HIDE);
    if (g_menu3_hwnd) ShowWindow(g_menu3_hwnd, SW_HIDE);
    if (g_num_edit) ShowWindow(g_num_edit, SW_HIDE);
    ui_metrics(&g_ui);
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void show_menu2(int row)
{
    g_openRow = row;
    g_openLevel = 1;
    if (g_menu3_hwnd) ShowWindow(g_menu3_hwnd, SW_HIDE);
    if (g_num_edit) ShowWindow(g_num_edit, SW_HIDE);
    ui_metrics(&g_ui);

    RECT mr;
    GetWindowRect(g_main_hwnd, &mr);
    POINT origin = { 0, 0 };
    ClientToScreen(g_main_hwnd, &origin);
    int sy = origin.y + g_ui.rows[row].y - g_ui.pad;
    int sx = mr.right - 2;
    SetWindowPos(g_menu2_hwnd, NULL, sx, sy, g_ui.menu2_w, g_ui.menu2_h,
                 SWP_NOACTIVATE);
    ShowWindow(g_menu2_hwnd, SW_SHOWNA);
    InvalidateRect(g_menu2_hwnd, NULL, TRUE);
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void show_menu3(int item)
{
    g_openLevel = 2;
    ui_metrics(&g_ui);
    RECT r2;
    GetWindowRect(g_menu2_hwnd, &r2);
    Box ib = ui_menu2_item(&g_ui, item);
    int sx = r2.right - 2;
    int sy = r2.top + ib.y;
    SetWindowPos(g_menu3_hwnd, NULL, sx, sy, g_ui.menu3_w, g_ui.menu3_h,
                 SWP_NOACTIVATE);
    ShowWindow(g_menu3_hwnd, SW_SHOWNA);
    if (g_thirdKind == 0) {
        Box eb = ui_menu3_item(&g_ui, 0);
        ShowWindow(g_num_edit, SW_SHOW);
        SetWindowPos(g_num_edit, NULL, g_ui.pad, eb.y,
                     g_ui.edit_w, g_ui.item_h, SWP_NOACTIVATE);
        wchar_t buf[32];
        swprintf(buf, 32, L"%d", g_openRow == 0 ? g_draft.duration_min : g_draft.opacity);
        SetWindowTextW(g_num_edit, buf);
        SetForegroundWindow(g_menu3_hwnd);
        SetFocus(g_num_edit);
    } else {
        ShowWindow(g_num_edit, SW_HIDE);
    }
    InvalidateRect(g_menu3_hwnd, NULL, TRUE);
}

static void main_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    HBRUSH bg = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(dc, &cr, bg);
    DeleteObject(bg);

    for (int i = 0; i < 4; i++) {
        wchar_t val[96];
        row_value(i, val, 96);
        wchar_t line[128];
        swprintf(line, 128, pt_wstr(PT_ID_ROW_FMT), row_title(i), val);
        draw_btn(dc, &g_ui, g_ui.rows[i], line, g_openRow == i, NULL);
    }
    draw_btn(dc, &g_ui, g_ui.b_default, pt_wstr(PT_ID_BTN_DEFAULT), FALSE, NULL);
    draw_btn(dc, &g_ui, g_ui.b_ok, pt_wstr(PT_ID_BTN_OK), TRUE, NULL);
    draw_btn(dc, &g_ui, g_ui.b_cancel, pt_wstr(PT_ID_BTN_EXIT), FALSE, NULL);
    draw_btn(dc, &g_ui, g_ui.b_about, pt_wstr(PT_ID_BTN_ABOUT), FALSE, NULL);
    draw_btn(dc, &g_ui, g_ui.b_zh, pt_wstr(PT_ID_BTN_ZH), pt_lang() == PT_LANG_ZH, NULL);
    draw_btn(dc, &g_ui, g_ui.b_en, pt_wstr(PT_ID_BTN_EN), pt_lang() == PT_LANG_EN, NULL);
    EndPaint(hwnd, &ps);
}

static void apply_lang(PtLang lang)
{
    pt_set_lang(lang);
    close_menus();
    SetWindowPos(g_main_hwnd, NULL, 0, 0, g_ui.main_w, g_ui.main_h,
                 SWP_NOMOVE | SWP_NOZORDER);
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void menu2_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    HBRUSH bg = CreateSolidBrush(RGB(248, 248, 248));
    FillRect(dc, &cr, bg);
    DeleteObject(bg);
    if (g_openRow < 0) { EndPaint(hwnd, &ps); return; }
    int n = menu2_count(g_openRow);
    for (int k = 0; k < n; k++) {
        Box b = ui_menu2_item(&g_ui, k);
        wchar_t label[64];
        swprintf(label, 64, L"%s%s", menu2_text(g_openRow, k),
                 menu2_has_child(g_openRow, k) ? L" ▸" : L"");
        BOOL sel = (menu2_has_child(g_openRow, k) && g_openLevel == 2)
                   || menu2_selected(g_openRow, k);
        draw_btn(dc, &g_ui, b, label, sel,
                 g_openRow == 1 && k < PRESET_COUNT ? pt_presets()[k].fg : NULL);
        if (g_openRow == 3 && k == 2) {
            RECT sep = { b.x + g_ui.gap, b.y + b.h + 1,
                         b.x + b.w - g_ui.gap, b.y + b.h + 2 };
            HBRUSH sb = CreateSolidBrush(RGB(190, 190, 190));
            FillRect(dc, &sep, sb);
            DeleteObject(sb);
        }
    }
    EndPaint(hwnd, &ps);
}

static void menu3_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    HBRUSH bg = CreateSolidBrush(RGB(248, 248, 248));
    FillRect(dc, &cr, bg);
    DeleteObject(bg);
    if (g_openLevel != 2) { EndPaint(hwnd, &ps); return; }
    int n = menu3_count();
    for (int k = 0; k < n; k++) {
        Box b = ui_menu3_item(&g_ui, k);
        if (g_thirdKind == 0 && k == 0) {
            draw_btn(dc, &g_ui, b, pt_wstr(PT_ID_CONFIRM_NUM), FALSE, NULL);
        } else {
            draw_btn(dc, &g_ui, b, menu3_text(k),
                     (g_thirdKind == 1 && k == 0 && g_draft.transparent_bg)
                     || (g_thirdKind == 2 && g_draft.sound_on == (k == 0)), NULL);
        }
    }
    EndPaint(hwnd, &ps);
}

static void main_click(int x, int y)
{
    if (in_box(g_ui.b_default, x, y)) { settings_defaults(&g_draft); close_menus(); return; }
    if (in_box(g_ui.b_about, x, y)) { show_about(g_main_hwnd); return; }
    if (in_box(g_ui.b_zh, x, y)) { apply_lang(PT_LANG_ZH); return; }
    if (in_box(g_ui.b_en, x, y)) { apply_lang(PT_LANG_EN); return; }
    if (in_box(g_ui.b_ok, x, y)) { g_modal_ok = TRUE; g_modal_done = TRUE; return; }
    if (in_box(g_ui.b_cancel, x, y)) { g_modal_quit = TRUE; g_modal_done = TRUE; return; }
    for (int i = 0; i < 4; i++) {
        if (in_box(g_ui.rows[i], x, y)) {
            if (g_openRow == i) close_menus();
            else show_menu2(i);
            return;
        }
    }
    close_menus();
}

static void menu2_click(int x, int y)
{
    if (g_openRow < 0) return;
    int n = menu2_count(g_openRow);
    for (int k = 0; k < n; k++) {
        Box b = ui_menu2_item(&g_ui, k);
        if (!in_box(b, x, y)) continue;
        if (menu2_has_child(g_openRow, k)) {
            g_thirdKind = (g_openRow == 3) ? 2 : (g_openRow == 1 ? 1 : 0);
            show_menu3(k);
            return;
        }
        int val = pt_menu2_value(g_openRow, k);
        if (g_openRow == 0) g_draft.duration_min = val;
        else if (g_openRow == 1) {
            g_draft.transparent_bg = true;
            memcpy(g_draft.fg, pt_presets()[k].fg, 3);
        } else if (g_openRow == 2) g_draft.opacity = val;
        else g_draft.end_action = (EndAction)k;
        close_menus();
        return;
    }
}

static void menu3_click(int x, int y)
{
    if (g_openLevel != 2) return;
    int n = menu3_count();
    for (int k = 0; k < n; k++) {
        Box b = ui_menu3_item(&g_ui, k);
        if (!in_box(b, x, y)) continue;
        if (g_thirdKind == 0) {
            wchar_t buf[32];
            if (g_num_edit) GetWindowTextW(g_num_edit, buf, 32);
            else buf[0] = 0;
            size_t n = wcslen(buf);
            if (n == 0 || n > 3) { MessageBeep(MB_ICONEXCLAMATION); return; }
            for (size_t i = 0; i < n; i++) {
                if (buf[i] < L'0' || buf[i] > L'9') {
                    MessageBeep(MB_ICONEXCLAMATION);
                    return;
                }
            }
            int v = pt_wtoi(buf);
            if (g_openRow == 0) {
                if (v < PT_DURATION_MIN || v > PT_DURATION_MAX) { MessageBeep(MB_ICONEXCLAMATION); return; }
                g_draft.duration_min = v;
            } else {
                if (v < PT_OPACITY_MIN || v > PT_OPACITY_MAX) { MessageBeep(MB_ICONEXCLAMATION); return; }
                g_draft.opacity = v;
            }
            close_menus();
        } else if (g_thirdKind == 1) {
            if (k == 0) { g_draft.transparent_bg = true; InvalidateRect(g_menu3_hwnd, NULL, TRUE); }
            else if (k == 1 || k == 2) {
                CHOOSECOLOR cc;
                static COLORREF custom[16];
                memset(&cc, 0, sizeof(cc));
                cc.lStructSize = sizeof(cc);
                cc.hwndOwner = g_menu3_hwnd;
                cc.lpCustColors = custom;
                cc.Flags = CC_RGBINIT | CC_FULLOPEN;
                cc.rgbResult = rgbref(k == 1 ? g_draft.bg : g_draft.fg);
                if (ChooseColorW(&cc)) {
                    if (k == 1) {
                        g_draft.transparent_bg = false;
                        bytes_from_colorref(cc.rgbResult, g_draft.bg);
                    } else bytes_from_colorref(cc.rgbResult, g_draft.fg);
                }
                InvalidateRect(g_menu3_hwnd, NULL, TRUE);
            } else close_menus();
        } else {
            g_draft.sound_on = (k == 0);
            close_menus();
        }
        return;
    }
}

static LRESULT CALLBACK menu_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_PAINT) {
        if (hwnd == g_menu2_hwnd) menu2_paint(hwnd);
        else menu3_paint(hwnd);
        return 0;
    }
    if (msg == WM_LBUTTONDOWN) {
        int x = (int)(short)LOWORD(lp);
        int y = (int)(short)HIWORD(lp);
        if (hwnd == g_menu2_hwnd) menu2_click(x, y);
        else menu3_click(x, y);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK settings_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT:
        main_paint(hwnd);
        return 0;
    case WM_LBUTTONDOWN:
        main_click((int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            g_modal_quit = TRUE;
            g_modal_done = TRUE;
        }
        return 0;
    case WM_CLOSE:
        g_modal_quit = TRUE;
        g_modal_done = TRUE;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static BOOL show_settings(void)
{
    static BOOL classes_registered = FALSE;
    if (!classes_registered) {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = settings_proc;
        wc.hInstance = g_hinst;
        wc.lpszClassName = L"PPTCountdownSettings";
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        RegisterClassW(&wc);

        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = menu_proc;
        wc.hInstance = g_hinst;
        wc.lpszClassName = L"PPTCountdownMenu";
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
        RegisterClassW(&wc);
        classes_registered = TRUE;
    }

    g_draft = g_settings;
    g_openRow = -1;
    g_openLevel = 0;
    g_modal_done = FALSE;
    g_modal_ok = FALSE;
    g_modal_quit = FALSE;
    ui_metrics(&g_ui);

    wchar_t caption[64];
    swprintf(caption, 64, pt_wstr(PT_ID_APP_TITLE_FMT), PPTCOUNTDOWN_VERSION_WIDE);
    LONG style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT wr = { 0, 0, g_ui.main_w, g_ui.main_h };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    HWND hwnd = CreateWindowExW(0, L"PPTCountdownSettings", caption, style,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                wr.right - wr.left, wr.bottom - wr.top,
                                NULL, NULL, g_hinst, NULL);
    g_main_hwnd = hwnd;

    g_menu2_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                   L"PPTCountdownMenu", L"", WS_POPUP | WS_BORDER,
                                   0, 0, g_ui.menu2_w, g_ui.menu2_h,
                                   hwnd, NULL, g_hinst, NULL);
    g_menu3_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                   L"PPTCountdownMenu", L"", WS_POPUP | WS_BORDER,
                                   0, 0, g_ui.menu3_w, g_ui.menu3_h,
                                   hwnd, NULL, g_hinst, NULL);
    g_num_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | ES_NUMBER | ES_AUTOHSCROLL,
                                 0, 0, 10, 10, g_menu3_hwnd, (HMENU)ID_EDIT,
                                 g_hinst, NULL);
    SendMessageW(g_num_edit, WM_SETFONT, (WPARAM)ui_font(), TRUE);
    ShowWindow(g_num_edit, SW_HIDE);

    RECT rc;
    GetWindowRect(hwnd, &rc);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - (rc.right - rc.left) - g_ui.menu2_w - g_ui.menu3_w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - (rc.bottom - rc.top)) / 2;
    if (sx < 4) sx = 4;
    if (sy < 4) sy = 4;
    SetWindowPos(hwnd, NULL, sx, sy, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    MSG msg;
    while (!g_modal_done) {
        if (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_modal_done = TRUE; g_modal_quit = TRUE; break; }
            if (msg.message == WM_KEYDOWN && g_openLevel == 2 && g_thirdKind == 0) {
                if (msg.wParam == VK_RETURN) {
                    Box b = ui_menu3_item(&g_ui, 0);
                    menu3_click(b.x + b.w / 2, b.y + b.h / 2);
                    continue;
                }
                if (msg.wParam == VK_ESCAPE) {
                    g_modal_quit = TRUE;
                    g_modal_done = TRUE;
                    break;
                }
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else Sleep(10);
    }
    DestroyWindow(g_main_hwnd);
    g_main_hwnd = NULL;
    g_menu2_hwnd = NULL;
    g_menu3_hwnd = NULL;
    g_num_edit = NULL;
    if (g_modal_quit) g_running = FALSE;
    else if (g_modal_ok) g_settings = g_draft;
    return g_modal_ok;
}

static void win_cleanup(void)
{
    remove_temp();
    for (int i = 0; i < g_hwnd_count; i++) DestroyWindow(g_hwnd[i]);
    safe_release(&g_ppt_app);
    safe_release(&g_wps_app);
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev; (void)cmd; (void)show;
    g_hinst = hinst;

    HANDLE mutex = CreateMutexW(NULL, TRUE, L"PPTCountdownSingleInstance");
    (void)mutex;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    CoInitialize(NULL);
    settings_defaults(&g_settings);

    if (!show_settings()) {
        win_cleanup();
        CoUninitialize();
        return 0;
    }

    core_init(&g_timer, &g_settings);
    core_start(&g_timer, &g_settings);
    write_temp(&g_timer.settings);
    beepseq_clear(&g_beepseq);

    WNDCLASSW wc;
    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = overlay_proc;
    wc.hInstance = hinst;
    wc.lpszClassName = L"PPTCountdown";
    RegisterClassW(&wc);
    g_overlay_w = overlay_width();
    create_overlays();

    RegisterHotKey(NULL, 1, MOD_CONTROL | MOD_ALT, 'S');
    RegisterHotKey(NULL, 2, MOD_CONTROL | MOD_ALT, 'R');
    RegisterHotKey(NULL, 3, MOD_CONTROL | MOD_ALT, 'Q');

    DWORD last_poll = 0;
    MSG msg;
    while (g_running) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_running = FALSE; break; }
            if (msg.message == WM_HOTKEY) {
                if (msg.wParam == 1) {
                    if (show_settings()) {
                        core_start(&g_timer, &g_settings);
                        write_temp(&g_timer.settings);
                    }
                } else if (msg.wParam == 2) {
                    core_reset(&g_timer);
                } else if (msg.wParam == 3) {
                    g_running = FALSE;
                }
            } else {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (!g_running) break;

        DWORD now = GetTickCount();
        if (now - last_poll >= 100) {
            BOOL fg = foreground_is_presenter();
            BOOL by_window = window_slideshow_running();
            IDispatch *app = fg ? connect_app() : NULL;
            BOOL by_com = (app && com_slideshow_running(app));
            BOOL running = by_window || by_com;
            if (running) g_saw_presenter = TRUE;

            if (core_tick(&g_timer, running, fg))
                beepseq_start(&g_beepseq, g_timer.settings.sound_on);
            beepseq_poll(&g_beepseq);

            BOOL blinking = (g_timer.state == ST_BLINK && running);
            g_blink_active = blinking;
            BOOL show = !blinking || ((now / 500) % 2 == 0);
            BOOL vis_changed = (show != g_blink_on);
            g_blink_on = show;

            OverlaySig sig;
            memset(&sig, 0, sizeof(sig));
            core_format(&g_timer, sig.text, sizeof(sig.text));
            sig.opacity = g_timer.settings.opacity;
            sig.transparent = g_timer.settings.transparent_bg || blinking;
            sig.blink_active = blinking;
            sig.show = show;
            memcpy(sig.fg, g_timer.settings.fg, 3);
            memcpy(sig.bg, g_timer.settings.bg, 3);

            BOOL first = !g_sig_valid;
            BOOL attr_changed = first || sig.opacity != g_last_sig.opacity ||
                                sig.transparent != g_last_sig.transparent;
            if (first || vis_changed || memcmp(&sig, &g_last_sig, sizeof(sig)) != 0) {
                g_last_sig = sig;
                g_sig_valid = TRUE;
                for (int i = 0; i < g_hwnd_count; i++) {
                    if (first || vis_changed) {
                        ShowWindow(g_hwnd[i], show ? SW_SHOWNOACTIVATE : SW_HIDE);
                        SetWindowPos(g_hwnd[i], HWND_TOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                    }
                    if (attr_changed) {
                        SetLayeredWindowAttributes(g_hwnd[i],
                            sig.transparent ? OVERLAY_KEY : 0,
                            (BYTE)(sig.opacity * 255 / 100),
                            sig.transparent ? (LWA_COLORKEY | LWA_ALPHA) : LWA_ALPHA);
                    }
                    InvalidateRect(g_hwnd[i], NULL, FALSE);
                }
            }

            if (g_saw_presenter && !presenter_process_exists()) {
                g_running = FALSE;
            }
            last_poll = now;
        }
        Sleep(20);
    }

    win_cleanup();
    CoUninitialize();
    return 0;
}
