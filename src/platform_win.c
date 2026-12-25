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
#include <fcntl.h>
#include <io.h>
#include <mmsystem.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <wchar.h>
#include <wctype.h>

#define IDM_SETTINGS      2001
#define IDM_RESET         2002
#define IDM_EXIT          2003
#define ID_EDIT           5001

#define OVERLAY_KEY       RGB(2, 3, 4)
#define PRESET_COUNT      PT_PRESET_COUNT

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

static HINSTANCE g_hinst;
static int g_overlay_w = 200;
static TimerCore g_timer;
static Settings g_settings;
static Settings g_draft;
static HWND *g_hwnd;
static int g_hwnd_cap;
static int g_hwnd_count;
static int g_right_margin = PT_OVERLAY_MARGIN;
static int g_top_margin = PT_OVERLAY_MARGIN;
static BOOL g_running = TRUE;
static BOOL g_dragging = FALSE;
static POINT g_drag_start;
static POINT g_win_start;
static IDispatch *g_ppt_app;
static IDispatch *g_wps_app;
static HWND g_slideshow_hwnd;
static BOOL g_blink_active = FALSE;
static HDC g_memdc;
static HBITMAP g_membmp;
static HGDIOBJ g_memold;
static int g_mem_w, g_mem_h;
static int64_t g_comCheckMs = 0;
static BOOL g_comSlideshow = FALSE;

static UiLayout g_ui;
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
static HFONT g_edit_font;

static wchar_t g_app_dir[MAX_PATH];
static wchar_t g_ini_path[MAX_PATH];
static wchar_t g_lang_dir[MAX_PATH];
static wchar_t g_custom_lang_dir[MAX_PATH];
static wchar_t g_lang_paths[PT_EXT_LANG_MAX_FILES][MAX_PATH];
static char g_lang_stems[PT_EXT_LANG_MAX_FILES][64];
static char g_lang_labels[PT_EXT_LANG_MAX_FILES][128];
static const char *g_lang_ptrs[PT_EXT_LANG_MAX_FILES];
static int g_lang_count;

static void win_cleanup(void);
static void overlay_memdc_free(void);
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

static void win_temp_write(const Settings *s)
{
    wchar_t path[MAX_PATH];
    temp_path(path, MAX_PATH);
    if (path[0] == 0) return;
    /* 先解链（不跟随符号链接），再 O_EXCL 独占创建，避免共享 TEMP 下的符号链接攻击 */
    _wremove(path);
    int fd = _wsopen(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                     _S_IREAD | _S_IWRITE);
    if (fd < 0) return;
    FILE *f = _fdopen(fd, "wb");
    if (!f) { _close(fd); return; }
    char buf[256];
    core_serialize_settings(s, buf, sizeof(buf));
    fputs(buf, f);
    fclose(f);
}

static void win_temp_remove(void)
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

/* ---------- 平台适配回调：只做系统调用，业务规则全部在 core.c / ui.c ---------- */

static int64_t win_now_ms(void)
{
    static LARGE_INTEGER freq;
    static BOOL initialized = FALSE;
    if (!initialized) {
        QueryPerformanceFrequency(&freq);
        initialized = TRUE;
    }
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return (int64_t)(counter.QuadPart * 1000 / freq.QuadPart);
}

static bool win_foreground(void)
{
    return foreground_is_presenter() ? true : false;
}

static bool win_slideshow_active(void)
{
    if (!foreground_is_presenter()) return false;
    /* 窗口检测已命中时直接返回；COM 查询节流到 200ms，减少 50Hz 跨进程调用 */
    if (window_slideshow_running()) return true;
    int64_t now = win_now_ms();
    if (now - g_comCheckMs >= 200) {
        g_comCheckMs = now;
        IDispatch *app = connect_app();
        g_comSlideshow = (app && com_slideshow_running(app)) ? TRUE : FALSE;
    }
    return g_comSlideshow ? true : false;
}

static bool win_presenter_exists(void)
{
    return presenter_process_exists() ? true : false;
}

static void win_beep(void)
{
    /* 清脆的「叮～」系统通知音，别名不可用时回退到 Asterisk 铃音 */
    if (!PlaySoundW(L"SystemNotification", NULL, SND_ALIAS | SND_ASYNC))
        MessageBeep(MB_ICONASTERISK);
}

/* 到点提示音在独立线程同步播放：不受 WPS 跨进程 COM 调用阻塞主线程影响，
 * 且每一声完整播完再播下一声，避免 SND_ASYNC 重入时后一声打断前一声。 */
static volatile LONG g_beep_gen;

typedef struct {
    int count;
    int interval_ms;
    LONG gen;
} BeepSeqArgs;

static DWORD WINAPI win_beep_seq_thread(LPVOID param)
{
    BeepSeqArgs *a = (BeepSeqArgs *)param;
    int64_t start_ms = win_now_ms();
    for (int i = 0; i < a->count; i++) {
        if (InterlockedCompareExchange(&g_beep_gen, 0, 0) != a->gen) break;
        /* 按起始时刻排拍，间隔保持 interval_ms；仅在上一声播完仍未到下一拍时等待，
         * 避免「声音时长 + 间隔」叠加导致 PowerPoint 下拍点变慢，同时保证不重叠打断 */
        if (i > 0) {
            int64_t wait = start_ms + (int64_t)i * a->interval_ms - win_now_ms();
            if (wait > 0) Sleep((DWORD)wait);
        }
        if (InterlockedCompareExchange(&g_beep_gen, 0, 0) != a->gen) break;
        if (!PlaySoundW(L"SystemNotification", NULL, SND_ALIAS | SND_SYNC))
            MessageBeep(MB_ICONASTERISK);
    }
    free(a);
    return 0;
}

static void win_beep_seq(int count, int interval_ms)
{
    LONG gen = InterlockedIncrement(&g_beep_gen);
    if (count <= 0 || interval_ms < 0) return;
    BeepSeqArgs *a = (BeepSeqArgs *)malloc(sizeof(*a));
    if (!a) return;
    a->count = count;
    a->interval_ms = interval_ms;
    a->gen = gen;
    HANDLE h = CreateThread(NULL, 0, win_beep_seq_thread, a, 0, NULL);
    if (!h) { free(a); return; }
    CloseHandle(h);
}

static void send_slideshow_escape(void)
{
    UINT scan = (UINT)MapVirtualKeyW(VK_ESCAPE, MAPVK_VK_TO_VSC);
    if (g_slideshow_hwnd && IsWindow(g_slideshow_hwnd)) {
        LPARAM down = (LPARAM)1 | ((LPARAM)scan << 16);
        LPARAM up = down | ((LPARAM)1 << 30) | ((LPARAM)1 << 31);
        PostMessageW(g_slideshow_hwnd, WM_KEYDOWN, VK_ESCAPE, down);
        PostMessageW(g_slideshow_hwnd, WM_KEYUP, VK_ESCAPE, up);
        for (int i = 0; i < 10 && IsWindowVisible(g_slideshow_hwnd); i++) Sleep(30);
        if (!IsWindowVisible(g_slideshow_hwnd)) return;
    }
    /* 兜底：到点时前台必为演示软件，直接向其发送真实 Esc 键 */
    INPUT inp[2];
    memset(inp, 0, sizeof(inp));
    inp[0].type = INPUT_KEYBOARD;
    inp[0].ki.wVk = VK_ESCAPE;
    inp[0].ki.wScan = (WORD)scan;
    inp[1].type = INPUT_KEYBOARD;
    inp[1].ki.wVk = VK_ESCAPE;
    inp[1].ki.wScan = (WORD)scan;
    inp[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inp, sizeof(INPUT));
}

static void win_exit_slideshow(void)
{
    BOOL exited = FALSE;
    IDispatch *app = connect_app();
    if (app) {
        IDispatch *view = slideshow_view(app);
        if (view) {
            HRESULT hr = call_method0(view, L"Exit");
            safe_release(&view);
            if (SUCCEEDED(hr)) {
                for (int i = 0; i < 10 && g_slideshow_hwnd &&
                     IsWindowVisible(g_slideshow_hwnd); i++) Sleep(30);
                if (!g_slideshow_hwnd || !IsWindowVisible(g_slideshow_hwnd))
                    exited = TRUE;
            }
        }
    }
    if (!exited) send_slideshow_escape();
}

static int ui_font_px_for(const Settings *s)
{
    NONCLIENTMETRICS ncm;
    memset(&ncm, 0, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    int px = 20;
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        int cap = ncm.lfCaptionFont.lfHeight;
        if (cap < 0) cap = -cap;
        if (cap > px) px = cap;
    }
    /* 小=原基线 20px，中=1.5 倍（约 30px，对齐 macOS），大=2 倍 */
    return (int)(px * ui_font_scale(s) + 0.5);
}

static int ui_font_px_value(void)
{
    return ui_font_px_for(&g_draft);
}

static const wchar_t *ui_font_face(void)
{
    if (pt_lang() == PT_LANG_ZH) return L"Microsoft YaHei";
    if (pt_lang() == PT_LANG_EXT) {
        const char *name = ui_ext_lang_name();
        if (name && (strcmp(name, "zh-TW") == 0 || strcmp(name, "ja") == 0 ||
                     strcmp(name, "ko") == 0)) return L"Microsoft YaHei";
    }
    /* 其余语言（含英文、拉丁与阿拉伯/希伯来系）使用系统现代 UI 字体 */
    return L"Segoe UI";
}

static HFONT ui_font_for(const Settings *s)
{
    return CreateFontW(-ui_font_px_for(s), 0, 0, 0, FW_NORMAL, 0, 0, 0,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                       DEFAULT_PITCH | FF_SWISS, ui_font_face());
}

static HFONT ui_font(void)
{
    return ui_font_for(&g_draft);
}

static void set_edit_font(void)
{
    HFONT f = ui_font();
    SendMessageW(g_num_edit, WM_SETFONT, (WPARAM)f, TRUE);
    if (g_edit_font) DeleteObject(g_edit_font);
    g_edit_font = f;
}

static int ui_text_w_for(const wchar_t *s, const Settings *settings)
{
    HDC dc = GetDC(NULL);
    HFONT f = ui_font_for(settings);
    HFONT old = (HFONT)SelectObject(dc, f);
    SIZE sz;
    GetTextExtentPoint32W(dc, s, (int)wcslen(s), &sz);
    SelectObject(dc, old);
    DeleteObject(f);
    ReleaseDC(NULL, dc);
    return sz.cx;
}

static double win_text_width(const char *utf8)
{
    wchar_t buf[256];
    int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, buf, 256);
    if (n <= 0) return 0;
    buf[255] = 0;
    return ui_text_w_for(buf, &g_draft);
}

static CorePlatform g_core_ops = {
    win_now_ms, win_foreground, win_slideshow_active, win_presenter_exists,
    win_beep, win_exit_slideshow, win_temp_write, win_temp_remove,
    win_beep_seq
};

static UiMetricsOps g_ui_ops = { 0, 0, win_text_width };

static void refresh_layout(void)
{
    g_ui_ops.font_size = ui_font_px_value();
    g_ui_ops.title_extra = GetSystemMetrics(SM_CXSIZE);
    ui_layout(&g_ui, &g_draft, g_openRow, g_thirdKind,
              g_lang_count, g_lang_ptrs, &g_ui_ops);
}

/* ---------- 悬浮窗 ---------- */

static int overlay_h(void)
{
    return (int)(PT_OVERLAY_H * ui_timer_font_scale(&g_settings));
}

static int overlay_width(void)
{
    HDC dc = GetDC(NULL);
    HFONT font = CreateFontW(-overlay_h(), 0, 0, 0, FW_BOLD, 0, 0, 0,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                             FIXED_PITCH | FF_MODERN, L"Consolas");
    HFONT old = (HFONT)SelectObject(dc, font);
    SIZE sz;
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
    int max_y = rc.bottom - 4 - overlay_h();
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
    g_top_margin = PT_OVERLAY_MARGIN;
    place_overlays();
}

static RECT g_about_link_rc;
static BOOL g_about_done;
static HFONT g_about_font;
static int g_about_line_h;

static int about_lines(wchar_t lines[4][160])
{
    wchar_t body[256];
    swprintf(body, 256, pt_wstr(PT_ID_ABOUT_BODY_FMT),
             PPTCOUNTDOWN_VERSION_WIDE, pt_wstr(PT_ID_COPYRIGHT));
    int n = 0;
    wchar_t *cur = body;
    for (int i = 0; i < 3 && *cur && n < 3; i++) {
        wchar_t *nl = wcschr(cur, L'\n');
        size_t len = nl ? (size_t)(nl - cur) : wcslen(cur);
        if (len >= 160) len = 159;
        wcsncpy(lines[n], cur, len);
        lines[n][len] = 0;
        n++;
        if (!nl) break;
        cur = nl + 1;
    }
    swprintf(lines[n], 160, L"%s%s", pt_wstr(PT_ID_GITHUB_LABEL),
             PPTCOUNTDOWN_GITHUB_PATH_WIDE);
    return n + 1;
}

static LRESULT CALLBACK about_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    enum { PAD = 20, ICON = 48, TEXT_X = 88 };
    int line_h = g_about_line_h;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT cr;
        GetClientRect(hwnd, &cr);
        FillRect(dc, &cr, (HBRUSH)(COLOR_BTNFACE + 1));
        HICON icon = LoadIconW(g_hinst, MAKEINTRESOURCEW(1));
        if (icon) DrawIconEx(dc, PAD, (cr.bottom - ICON) / 2, icon,
                             ICON, ICON, 0, NULL, DI_NORMAL);
        wchar_t lines[4][160];
        int n = about_lines(lines);
        HFONT old = (HFONT)SelectObject(dc, g_about_font);
        COLORREF text_color = GetSysColor(COLOR_BTNTEXT);
        COLORREF prev = SetTextColor(dc, text_color);
        for (int i = 0; i < n; i++) {
            RECT tr = { TEXT_X, PAD + i * line_h, cr.right - PAD, PAD + (i + 1) * line_h };
            if (i == n - 1) {
                SIZE sz;
                GetTextExtentPoint32W(dc, lines[i], (int)wcslen(lines[i]), &sz);
                g_about_link_rc = tr;
                g_about_link_rc.right = tr.left + sz.cx + 4;
                DrawTextW(dc, lines[i], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                HPEN pen = CreatePen(PS_SOLID, 1, text_color);
                HPEN oldpen = (HPEN)SelectObject(dc, pen);
                MoveToEx(dc, g_about_link_rc.left, g_about_link_rc.bottom - 3, NULL);
                LineTo(dc, g_about_link_rc.right, g_about_link_rc.bottom - 3);
                SelectObject(dc, oldpen);
                DeleteObject(pen);
            } else {
                DrawTextW(dc, lines[i], -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            }
        }
        SetTextColor(dc, prev);
        SelectObject(dc, old);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        POINT pt = { (int)(short)LOWORD(lp), (int)(short)HIWORD(lp) };
        if (PtInRect(&g_about_link_rc, pt)) {
            const wchar_t *url = pt_lang() == PT_LANG_ZH
                                 ? PPTCOUNTDOWN_GITHUB_README_URL_WIDE
                                 : PPTCOUNTDOWN_GITHUB_EN_README_URL_WIDE;
            ShellExecuteW(NULL, L"open", url, NULL, NULL, SW_SHOWNORMAL);
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE || wp == VK_RETURN) { g_about_done = TRUE; return 0; }
        break;
    case WM_CLOSE:
    case WM_DESTROY:
        g_about_done = TRUE;
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void show_about(HWND parent)
{
    static BOOL registered = FALSE;
    if (!registered) {
        WNDCLASSW wc;
        memset(&wc, 0, sizeof(wc));
        wc.lpfnWndProc = about_proc;
        wc.hInstance = g_hinst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"PPTCountdownAbout";
        if (!RegisterClassW(&wc)) return;
        registered = TRUE;
    }
    /* Windows SDK rpcndr.h 将 small 定义为类型名，避免与局部变量冲突 */
    Settings small_settings = g_settings;
    small_settings.font_size = FONT_SMALL;
    int px = ui_font_px_for(&small_settings);
    g_about_font = CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                               CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                               DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei");
    g_about_line_h = (int)(px * 1.4 + 0.5);
    if (g_about_line_h < 24) g_about_line_h = 24;
    wchar_t lines[4][160];
    int n = about_lines(lines);
    HDC dc = GetDC(NULL);
    HFONT old = (HFONT)SelectObject(dc, g_about_font);
    enum { PAD = 20, ICON = 48, TEXT_X = 88 };
    int w = 320, h = 2 * PAD + n * g_about_line_h;
    if (h < ICON + 2 * PAD) h = ICON + 2 * PAD;
    for (int i = 0; i < n; i++) {
        SIZE sz;
        GetTextExtentPoint32W(dc, lines[i], (int)wcslen(lines[i]), &sz);
        if (sz.cx + TEXT_X + PAD > w) w = sz.cx + TEXT_X + PAD;
    }
    SelectObject(dc, old);
    ReleaseDC(NULL, dc);

    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    DWORD ex = WS_EX_DLGMODALFRAME;
    RECT rc = { 0, 0, w, h };
    AdjustWindowRectEx(&rc, style, FALSE, ex);
    RECT pr;
    GetWindowRect(parent, &pr);
    int x = pr.left + (pr.right - pr.left - (rc.right - rc.left)) / 2;
    int y = pr.top + (pr.bottom - pr.top - (rc.bottom - rc.top)) / 2;
    HWND hw = CreateWindowExW(ex, L"PPTCountdownAbout", pt_wstr(PT_ID_ABOUT_TITLE),
                              style, x, y, rc.right - rc.left, rc.bottom - rc.top,
                              parent, NULL, g_hinst, NULL);
    if (!hw) return;
    g_about_done = FALSE;
    EnableWindow(parent, FALSE);
    ShowWindow(hw, SW_SHOW);
    MSG msg;
    while (!g_about_done && GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(parent, TRUE);
    DestroyWindow(hw);
    DeleteObject(g_about_font);
    g_about_font = NULL;
}

static BOOL CALLBACK monitor_enum(HMONITOR mon, HDC hdc, LPRECT rect, LPARAM data)
{
    (void)hdc; (void)rect; (void)data;
    if (g_hwnd_count >= g_hwnd_cap) return TRUE;
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);
    if (!g_settings.show_ext && !(mi.dwFlags & MONITORINFOF_PRIMARY)) return TRUE;
    HWND hw = CreateWindowExW(WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                              L"PPTCountdown", L"", WS_POPUP,
                              mi.rcMonitor.right - g_right_margin - g_overlay_w,
                              mi.rcMonitor.top + g_top_margin, g_overlay_w, overlay_h(),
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
    int monitors = GetSystemMetrics(SM_CMONITORS);
    if (monitors < 1) monitors = 1;
    g_hwnd_cap = monitors;
    g_hwnd = (HWND *)calloc((size_t)g_hwnd_cap, sizeof(HWND));
    if (!g_hwnd) { g_hwnd_cap = 0; return; }
    g_hwnd_count = 0;
    EnumDisplayMonitors(NULL, NULL, monitor_enum, 0);
}

static void rebuild_overlays(void)
{
    g_overlay_w = overlay_width();
    for (int i = 0; i < g_hwnd_count; i++) DestroyWindow(g_hwnd[i]);
    free(g_hwnd);
    g_hwnd = NULL;
    g_hwnd_cap = 0;
    g_hwnd_count = 0;
    create_overlays();
}

/* 悬浮窗先在内存 DC 完整绘好，再一次性 BitBlt 提交到分层窗口，
 * 避免「先清屏、再多次 DrawTextW」在低刷新率屏上露出中间帧而整块闪 */
static HDC overlay_memdc(int w, int h)
{
    if (w <= 0 || h <= 0) return NULL;
    if (!g_memdc || w != g_mem_w || h != g_mem_h) {
        overlay_memdc_free();
        HDC screen = GetDC(NULL);
        g_memdc = CreateCompatibleDC(screen);
        g_membmp = CreateCompatibleBitmap(screen, w, h);
        ReleaseDC(NULL, screen);
        if (!g_memdc || !g_membmp) {
            if (g_memdc) DeleteDC(g_memdc);
            if (g_membmp) DeleteObject(g_membmp);
            g_memdc = NULL;
            g_membmp = NULL;
            return NULL;
        }
        g_memold = SelectObject(g_memdc, g_membmp);
        g_mem_w = w;
        g_mem_h = h;
    }
    return g_memdc;
}

static LRESULT CALLBACK overlay_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        int ow = rc.right - rc.left;
        int oh = rc.bottom - rc.top;
        HDC mdc = overlay_memdc(ow, oh);
        if (!mdc) { EndPaint(hwnd, &ps); return 0; }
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
        HFONT font = CreateFontW(-h, 0, 0, 0, FW_BOLD, 0, 0, 0,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
        HFONT old = (HFONT)SelectObject(mdc, font);
        SIZE sz;
        GetTextExtentPoint32W(mdc, wbuf, (int)wcslen(wbuf), &sz);
        int tx = (rc.left + rc.right - (int)sz.cx) / 2;
        if (tx < 2) tx = 2;

        if (blink) {
            HBRUSH key = CreateSolidBrush(OVERLAY_KEY);
            FillRect(mdc, &rc, key);
            DeleteObject(key);
            RECT banner = { tx - 8, rc.top, tx + (int)sz.cx + 8, rc.bottom };
            if (banner.left < rc.left) banner.left = rc.left;
            if (banner.right > rc.right) banner.right = rc.right;
            HBRUSH red = CreateSolidBrush(RGB(255, 0, 0));
            FillRect(mdc, &banner, red);
            DeleteObject(red);
        } else {
            HBRUSH brush = CreateSolidBrush(bg);
            FillRect(mdc, &rc, brush);
            DeleteObject(brush);
        }

        SetBkMode(mdc, TRANSPARENT);
        SetTextColor(mdc, fg);
        if (transparent) {
            COLORREF outline = (GetRValue(fg) + GetGValue(fg) + GetBValue(fg)) > 380
                               ? RGB(0, 0, 0) : RGB(255, 255, 255);
            SetTextColor(mdc, outline);
            for (int ox = -2; ox <= 2; ox++) {
                for (int oy = -2; oy <= 2; oy++) {
                    if (ox * ox + oy * oy > 4) continue;
                    RECT tr = { rc.left + ox, rc.top + oy, rc.right + ox, rc.bottom + oy };
                    DrawTextW(mdc, wbuf, -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                }
            }
            SetTextColor(mdc, fg);
        }
        DrawTextW(mdc, wbuf, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        BitBlt(dc, 0, 0, ow, oh, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, old);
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
    case WM_MEASUREITEM: {
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
        if (mi->CtlType == ODT_MENU) {
            const wchar_t *text = (const wchar_t *)(ULONG_PTR)mi->itemData;
            int px = ui_font_px_for(&g_settings);
            int pad = (int)(px * 0.4 + 0.5);
            int gap = (int)(px * 0.2 + 0.5);
            if (gap < 2) gap = 2;
            mi->itemWidth = ui_text_w_for(text, &g_settings) + 2 * pad + 8;
            mi->itemHeight = px + 2 * gap + 2;
        }
        return TRUE;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT *di = (DRAWITEMSTRUCT *)lp;
        if (di->CtlType == ODT_MENU) {
            const wchar_t *text = (const wchar_t *)(ULONG_PTR)di->itemData;
            int px = ui_font_px_for(&g_settings);
            int pad = (int)(px * 0.4 + 0.5);
            BOOL selected = (di->itemState & ODS_SELECTED) != 0;
            HBRUSH bg = CreateSolidBrush(selected ? RGB(0, 0, 180) : RGB(248, 248, 248));
            FillRect(di->hDC, &di->rcItem, bg);
            DeleteObject(bg);
            SetBkMode(di->hDC, TRANSPARENT);
            SetTextColor(di->hDC, selected ? RGB(255, 255, 255) : RGB(0, 0, 0));
            HFONT f = ui_font_for(&g_settings);
            HFONT old = (HFONT)SelectObject(di->hDC, f);
            RECT tr = di->rcItem;
            tr.left += pad;
            DrawTextW(di->hDC, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            SelectObject(di->hDC, old);
            DeleteObject(f);
        }
        return TRUE;
    }
    case WM_RBUTTONUP: {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING | MF_OWNERDRAW, IDM_SETTINGS, pt_wstr(PT_ID_MENU_SETTINGS));
        AppendMenuW(menu, MF_STRING | MF_OWNERDRAW, IDM_RESET, pt_wstr(PT_ID_MENU_RESET));
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_STRING | MF_OWNERDRAW, IDM_EXIT, pt_wstr(PT_ID_MENU_EXIT));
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
                g_core_ops.temp_write(&g_timer.settings);
                rebuild_overlays();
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

/* ---------- 可选配置与外置语言文件（配置在 exe 目录，语言另可指定目录） ---------- */

static void win_app_paths(void)
{
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) { g_app_dir[0] = 0; g_ini_path[0] = 0; g_lang_dir[0] = 0; return; }
    wchar_t *slash = wcsrchr(exe, L'\\');
    if (slash) *slash = 0; else exe[0] = 0;
    wcscpy(g_app_dir, exe);
    swprintf(g_ini_path, MAX_PATH, L"%s\\" PPTCOUNTDOWN_APP_NAME_WIDE L".ini", g_app_dir);
    swprintf(g_lang_dir, MAX_PATH, L"%s\\lang", g_app_dir);
}

static void win_scan_dir(const wchar_t *dir)
{
    if (!dir || !*dir || g_lang_count >= PT_EXT_LANG_MAX_FILES) return;
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, MAX_PATH, L"%s\\*.lang", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (g_lang_count >= PT_EXT_LANG_MAX_FILES) break;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        wchar_t *dot = wcsrchr(fd.cFileName, L'.');
        if (!dot) continue;
        *dot = 0;
        if (!*fd.cFileName) continue;
        char stem[64];
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, stem, sizeof(stem), NULL, NULL) <= 0) continue;
        int dup = 0;
        for (int i = 0; i < g_lang_count; i++)
            if (strcmp(g_lang_stems[i], stem) == 0) { dup = 1; break; }
        if (dup) continue;
        wchar_t full[MAX_PATH];
        swprintf(full, MAX_PATH, L"%s\\%s.lang", dir, fd.cFileName);
        char full_u8[MAX_PATH * 3];
        if (WideCharToMultiByte(CP_UTF8, 0, full, -1, full_u8, sizeof(full_u8), NULL, NULL) <= 0) continue;
        strcpy(g_lang_stems[g_lang_count], stem);
        wcscpy(g_lang_paths[g_lang_count], full);
        ui_lang_display_name(full_u8, stem, g_lang_labels[g_lang_count],
                             sizeof(g_lang_labels[0]));
        g_lang_ptrs[g_lang_count] = g_lang_labels[g_lang_count];
        g_lang_count++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void win_sort_langs(void)
{
    for (int i = 1; i < g_lang_count; i++) {
        int pi = ui_lang_priority(g_lang_stems[i]);
        int j = i - 1;
        while (j >= 0 && ui_lang_priority(g_lang_stems[j]) > pi) j--;
        if (j == i - 1) continue;
        char stem[64], label[128];
        wchar_t path[MAX_PATH];
        strcpy(stem, g_lang_stems[i]); strcpy(label, g_lang_labels[i]);
        wcscpy(path, g_lang_paths[i]);
        for (int k = i; k > j + 1; k--) {
            strcpy(g_lang_stems[k], g_lang_stems[k - 1]);
            strcpy(g_lang_labels[k], g_lang_labels[k - 1]);
            wcscpy(g_lang_paths[k], g_lang_paths[k - 1]);
        }
        strcpy(g_lang_stems[j + 1], stem);
        strcpy(g_lang_labels[j + 1], label);
        wcscpy(g_lang_paths[j + 1], path);
    }
    for (int i = 0; i < g_lang_count; i++) g_lang_ptrs[i] = g_lang_labels[i];
}

static void win_scan_langs(void)
{
    g_lang_count = 0;
    win_scan_dir(g_lang_dir);
    win_scan_dir(g_custom_lang_dir);
    win_sort_langs();
}

static void win_load_config(void)
{
    if (!g_ini_path[0]) return;
    FILE *f = _wfopen(g_ini_path, L"rb");
    if (!f) return;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    Settings s;
    char lang[64], langdir[1024];
    if (!core_parse_settings(buf, &s, lang, sizeof(lang),
                             langdir, sizeof(langdir))) return;
    g_settings = s;
    if (langdir[0])
        MultiByteToWideChar(CP_UTF8, 0, langdir, -1, g_custom_lang_dir, MAX_PATH);
    win_scan_langs();
    if (lang[0]) {
        for (int i = 0; i < g_lang_count; i++) {
            if (strcmp(g_lang_stems[i], lang) != 0) continue;
            char path_utf8[MAX_PATH * 3];
            if (WideCharToMultiByte(CP_UTF8, 0, g_lang_paths[i], -1,
                                    path_utf8, sizeof(path_utf8), NULL, NULL) > 0) {
                if (ui_load_lang_file(path_utf8, g_lang_stems[i])) pt_set_lang(PT_LANG_EXT);
            }
            break;
        }
    }
}

static void win_save_config(void)
{
    if (!g_ini_path[0]) return;
    if (!g_settings.save_config) { _wremove(g_ini_path); return; }
    char buf[512];
    core_serialize_settings(&g_settings, buf, sizeof(buf));
    FILE *f = _wfopen(g_ini_path, L"wb");
    if (!f) return;
    fputs(buf, f);
    if (pt_lang() == PT_LANG_EXT && ui_ext_lang_name()[0])
        fprintf(f, "lang=%s\n", ui_ext_lang_name());
    if (g_custom_lang_dir[0]) {
        char dir_u8[MAX_PATH * 3];
        if (WideCharToMultiByte(CP_UTF8, 0, g_custom_lang_dir, -1,
                                dir_u8, sizeof(dir_u8), NULL, NULL) > 0)
            fprintf(f, "langdir=%s\n", dir_u8);
    }
    fclose(f);
}

/* ---------- 设置界面 ---------- */

static const wchar_t *row_title(int row) { return pt_wstr(pt_row_title(row)); }
static const wchar_t *menu2_text(int row, int k) { return pt_wstr(pt_menu2_label(row, k)); }
static BOOL menu2_selected(int row, int k) { return pt_menu2_selected(row, k, &g_draft) ? TRUE : FALSE; }
static BOOL menu2_has_child(int row, int k) { return pt_menu2_has_child(row, k) ? TRUE : FALSE; }
static int menu3_count(void) { return pt_menu3_count(g_thirdKind); }
static const wchar_t *menu3_text(int k) { return pt_wstr(pt_menu3_label(g_thirdKind, k)); }

static void row_value(int row, wchar_t *out, size_t len)
{
    char buf[128];
    pt_row_value(row, &g_draft, buf, sizeof(buf));
    MultiByteToWideChar(CP_UTF8, 0, buf, -1, out, (int)len);
    out[len - 1] = 0;
}

static BOOL in_box(UiBox b, int x, int y)
{
    return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h;
}

static void draw_btn(HDC dc, UiBox b, const wchar_t *text,
                     BOOL selected, const unsigned char *swatch_fg, BOOL center)
{
    RECT r = { (int)b.x, (int)b.y, (int)(b.x + b.w), (int)(b.y + b.h) };
    HBRUSH br = CreateSolidBrush(selected ? RGB(32, 96, 200) : RGB(242, 242, 242));
    FillRect(dc, &r, br);
    DeleteObject(br);
    DrawEdge(dc, &r, selected ? BDR_SUNKENOUTER : BDR_RAISEDOUTER, BF_RECT);

    int tx = (int)(b.x + g_ui.pad);
    if (swatch_fg) {
        int sy = (int)(b.y + g_ui.gap);
        int sh = (int)(b.h - 2 * g_ui.gap);
        RECT sw = { tx, sy, tx + (int)g_ui.swatch_w, sy + sh };
        HBRUSH sf = CreateSolidBrush(rgbref(swatch_fg));
        FillRect(dc, &sw, sf);
        DeleteObject(sf);
        DrawEdge(dc, &sw, BDR_RAISEDOUTER, BF_RECT);
        tx += (int)(g_ui.swatch_w + g_ui.swatch_gap);
    }
    if (!center) r.left = tx;
    HFONT font = ui_font();
    HFONT old = (HFONT)SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, selected ? RGB(255, 255, 255) : RGB(20, 20, 20));
    DrawTextW(dc, text, -1, &r,
              (center ? DT_CENTER : DT_LEFT) | DT_VCENTER | DT_SINGLELINE);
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
    refresh_layout();
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void show_menu2(int row)
{
    g_openRow = row;
    g_openLevel = 1;
    if (g_menu3_hwnd) ShowWindow(g_menu3_hwnd, SW_HIDE);
    if (g_num_edit) ShowWindow(g_num_edit, SW_HIDE);
    refresh_layout();

    RECT mr;
    GetWindowRect(g_main_hwnd, &mr);
    POINT origin = { 0, 0 };
    ClientToScreen(g_main_hwnd, &origin);
    int sy = origin.y + (int)g_ui.rows[row].y - (int)g_ui.pad;
    SetWindowPos(g_menu2_hwnd, NULL, mr.right - 2, sy,
                 (int)g_ui.menu2_w, (int)g_ui.menu2_h, SWP_NOACTIVATE);
    ShowWindow(g_menu2_hwnd, SW_SHOWNA);
    InvalidateRect(g_menu2_hwnd, NULL, TRUE);
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void show_menu_lang(void)
{
    g_openRow = PT_OPEN_LANG;
    g_openLevel = 1;
    if (g_menu3_hwnd) ShowWindow(g_menu3_hwnd, SW_HIDE);
    if (g_num_edit) ShowWindow(g_num_edit, SW_HIDE);
    win_scan_langs();
    refresh_layout();
    RECT mr;
    GetWindowRect(g_main_hwnd, &mr);
    POINT origin = { 0, 0 };
    ClientToScreen(g_main_hwnd, &origin);
    int sy = origin.y + (int)g_ui.pad;
    SetWindowPos(g_menu2_hwnd, NULL, mr.right - 2, sy,
                 (int)g_ui.menu_lang_w, (int)g_ui.menu_lang_h, SWP_NOACTIVATE);
    ShowWindow(g_menu2_hwnd, SW_SHOWNA);
    InvalidateRect(g_menu2_hwnd, NULL, TRUE);
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void show_menu3(int item)
{
    g_openLevel = 2;
    refresh_layout();
    RECT r2;
    GetWindowRect(g_menu2_hwnd, &r2);
    UiBox ib = g_ui.menu2_items[item];
    int sx = r2.right - 2;
    int sy = r2.top + (int)ib.y;
    SetWindowPos(g_menu3_hwnd, NULL, sx, sy,
                 (int)g_ui.menu3_w, (int)g_ui.menu3_h, SWP_NOACTIVATE);
    ShowWindow(g_menu3_hwnd, SW_SHOWNA);
    if (g_thirdKind == 0) {
        UiBox eb = g_ui.menu3_items[0];
        set_edit_font();
        ShowWindow(g_num_edit, SW_SHOW);
        SetWindowPos(g_num_edit, NULL, (int)g_ui.pad, (int)eb.y,
                     (int)g_ui.edit_w, (int)g_ui.item_h, SWP_NOACTIVATE);
        wchar_t buf[32];
        swprintf(buf, 32, L"%d", g_openRow == PT_ROW_TIME ? g_draft.duration_min : g_draft.opacity);
        SetWindowTextW(g_num_edit, buf);
        SetForegroundWindow(g_menu3_hwnd);
        SetFocus(g_num_edit);
    } else {
        ShowWindow(g_num_edit, SW_HIDE);
    }
    InvalidateRect(g_menu3_hwnd, NULL, TRUE);
}

static void apply_layout(void)
{
    refresh_layout();
    if (g_num_edit) set_edit_font();
    /* main_w/main_h 是客户区尺寸，需换算为含标题栏与边框的窗口外框尺寸 */
    LONG style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT wr = { 0, 0, (int)g_ui.main_w, (int)g_ui.main_h };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    SetWindowPos(g_main_hwnd, NULL, 0, 0, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOMOVE | SWP_NOZORDER);
    InvalidateRect(g_main_hwnd, NULL, TRUE);
}

static void apply_lang(PtLang lang)
{
    pt_set_lang(lang);
    close_menus();
    apply_layout();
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

    for (int i = 0; i < PT_ROW_COUNT; i++) {
        wchar_t val[96], line[128];
        row_value(i, val, 96);
        swprintf(line, 128, pt_wstr(PT_ID_ROW_FMT), row_title(i), val);
        draw_btn(dc, g_ui.rows[i], line, g_openRow == i, NULL, FALSE);
    }
    draw_btn(dc, g_ui.b_readme, pt_wstr(PT_ID_BTN_README), FALSE, NULL, TRUE);
    draw_btn(dc, g_ui.b_zh, pt_wstr(PT_ID_BTN_ZH), pt_lang() == PT_LANG_ZH, NULL, TRUE);
    draw_btn(dc, g_ui.b_en, pt_wstr(PT_ID_BTN_EN), pt_lang() == PT_LANG_EN, NULL, TRUE);
    draw_btn(dc, g_ui.b_other, pt_wstr(PT_ID_BTN_OTHER), g_openRow == PT_OPEN_LANG, NULL, TRUE);
    int active = ui_profile_index(&g_draft);
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        draw_btn(dc, g_ui.b_preset[i],
                 pt_wstr((PtStrId)(PT_ID_BTN_PROFILE_GENTLE + i)), active == i, NULL, TRUE);
    }
    draw_btn(dc, g_ui.b_save, pt_wstr(PT_ID_BTN_SAVE), g_draft.save_config, NULL, TRUE);
    draw_btn(dc, g_ui.b_ok, pt_wstr(PT_ID_BTN_OK), TRUE, NULL, TRUE);
    draw_btn(dc, g_ui.b_cancel, pt_wstr(PT_ID_BTN_EXIT), FALSE, NULL, TRUE);
    draw_btn(dc, g_ui.b_about, pt_wstr(PT_ID_BTN_ABOUT), FALSE, NULL, TRUE);
    EndPaint(hwnd, &ps);
}

static void lang_label(int k, wchar_t *out, int len)
{
    int files = g_lang_count > 0 ? g_lang_count : 1;
    const char *utf8;
    if (k < g_lang_count) utf8 = g_lang_labels[k];
    else if (k < files) utf8 = pt_str(PT_ID_LANG_NONE);
    else if (k == files) utf8 = pt_str(PT_ID_LANG_CHOOSE_DIR);
    else utf8 = pt_str(PT_ID_LANG_DOWNLOAD);
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, len);
    out[len - 1] = 0;
}

static void menu_lang_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    HBRUSH bg = CreateSolidBrush(RGB(248, 248, 248));
    FillRect(dc, &cr, bg);
    DeleteObject(bg);
    int files = g_lang_count > 0 ? g_lang_count : 1;
    int n = files + 2;
    for (int k = 0; k < n && k < PT_LANG_MENU_MAX; k++) {
        wchar_t label[128];
        lang_label(k, label, 128);
        BOOL sel = k < files && g_lang_count > 0 && pt_lang() == PT_LANG_EXT
                   && strcmp(ui_ext_lang_name(), g_lang_stems[k]) == 0;
        draw_btn(dc, g_ui.menu_lang_items[k], label, sel, NULL, FALSE);
        if (k == files - 1) {
            UiBox b = g_ui.menu_lang_items[k];
            RECT sep = { (int)(b.x + g_ui.gap), (int)(b.y + b.h + 1),
                         (int)(b.x + b.w - g_ui.gap), (int)(b.y + b.h + 2) };
            HBRUSH sb = CreateSolidBrush(RGB(190, 190, 190));
            FillRect(dc, &sep, sb);
            DeleteObject(sb);
        }
    }
    EndPaint(hwnd, &ps);
}

static BOOL win_pick_lang_dir(wchar_t *out)
{
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = g_main_hwnd;
    bi.lpszTitle = pt_wstr(PT_ID_LANG_CHOOSE_DIR);
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return FALSE;
    BOOL ok = SHGetPathFromIDListW(pidl, out);
    CoTaskMemFree(pidl);
    return ok && out[0];
}

static void menu_lang_click(int x, int y)
{
    int files = g_lang_count > 0 ? g_lang_count : 1;
    int n = files + 2;
    for (int k = 0; k < n && k < PT_LANG_MENU_MAX; k++) {
        if (!in_box(g_ui.menu_lang_items[k], x, y)) continue;
        if (k < files) {
            if (k < g_lang_count) {
                char path_utf8[MAX_PATH * 3];
                if (WideCharToMultiByte(CP_UTF8, 0, g_lang_paths[k], -1,
                                        path_utf8, sizeof(path_utf8), NULL, NULL) > 0) {
                    if (!ui_load_lang_file(path_utf8, g_lang_stems[k]))
                        MessageBeep(MB_ICONEXCLAMATION);
                    else pt_set_lang(PT_LANG_EXT);
                }
            }
            close_menus();
            apply_layout();
        } else if (k == files) {
            wchar_t chosen[MAX_PATH];
            if (win_pick_lang_dir(chosen)) {
                wcscpy(g_custom_lang_dir, chosen);
                win_scan_langs();
                refresh_layout();
                SetWindowPos(g_menu2_hwnd, NULL, 0, 0,
                             (int)g_ui.menu_lang_w, (int)g_ui.menu_lang_h,
                             SWP_NOMOVE | SWP_NOACTIVATE);
                InvalidateRect(g_menu2_hwnd, NULL, TRUE);
                InvalidateRect(g_main_hwnd, NULL, TRUE);
            }
        } else {
            ShellExecuteW(NULL, L"open", PPTCOUNTDOWN_GITHUB_LANG_URL_WIDE,
                          NULL, NULL, SW_SHOWNORMAL);
            close_menus();
        }
        return;
    }
}

static void menu2_paint(HWND hwnd)
{
    if (g_openRow == PT_OPEN_LANG) { menu_lang_paint(hwnd); return; }
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT cr;
    GetClientRect(hwnd, &cr);
    HBRUSH bg = CreateSolidBrush(RGB(248, 248, 248));
    FillRect(dc, &cr, bg);
    DeleteObject(bg);
    if (g_openRow < 0) { EndPaint(hwnd, &ps); return; }
    if (g_openRow == PT_OPEN_LANG) { EndPaint(hwnd, &ps); return; }
    int n = pt_menu2_count(g_openRow);
    for (int k = 0; k < n; k++) {
        wchar_t label[64];
        swprintf(label, 64, L"%s%s", menu2_text(g_openRow, k),
                 menu2_has_child(g_openRow, k) ? L" ▸" : L"");
        BOOL sel = (menu2_has_child(g_openRow, k) && g_openLevel == 2)
                   || menu2_selected(g_openRow, k);
        UiBox b = g_ui.menu2_items[k];
        draw_btn(dc, b, label, sel,
                 g_openRow == PT_ROW_COLOR && k < PRESET_COUNT ? pt_presets()[k].fg : NULL, FALSE);
        if (g_openRow == PT_ROW_ACTION && k == 2) {
            RECT sep = { (int)(b.x + g_ui.gap), (int)(b.y + b.h + 1),
                         (int)(b.x + b.w - g_ui.gap), (int)(b.y + b.h + 2) };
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
        if (g_thirdKind == 0 && k == 0) {
            draw_btn(dc, g_ui.menu3_items[k], pt_wstr(PT_ID_CONFIRM_NUM), FALSE, NULL, FALSE);
        } else {
            draw_btn(dc, g_ui.menu3_items[k], menu3_text(k),
                     (g_thirdKind == 1 && k == 0 && g_draft.transparent_bg)
                     || (g_thirdKind == 2 && g_draft.sound_on == (k == 0)), NULL, FALSE);
        }
    }
    EndPaint(hwnd, &ps);
}

static void main_click(int x, int y)
{
    if (in_box(g_ui.b_readme, x, y)) {
        const wchar_t *url = pt_lang() == PT_LANG_ZH
                             ? PPTCOUNTDOWN_GITHUB_README_URL_WIDE
                             : PPTCOUNTDOWN_GITHUB_EN_README_URL_WIDE;
        ShellExecuteW(NULL, L"open", url, NULL, NULL, SW_SHOWNORMAL);
        return;
    }
    if (in_box(g_ui.b_zh, x, y)) { apply_lang(PT_LANG_ZH); return; }
    if (in_box(g_ui.b_en, x, y)) { apply_lang(PT_LANG_EN); return; }
    if (in_box(g_ui.b_other, x, y)) {
        if (g_openRow == PT_OPEN_LANG) close_menus();
        else show_menu_lang();
        return;
    }
    if (in_box(g_ui.b_save, x, y)) {
        g_draft.save_config = !g_draft.save_config;
        apply_layout();
        return;
    }
    if (in_box(g_ui.b_ok, x, y)) { g_modal_ok = TRUE; g_modal_done = TRUE; return; }
    if (in_box(g_ui.b_cancel, x, y)) { g_modal_quit = TRUE; g_modal_done = TRUE; return; }
    if (in_box(g_ui.b_about, x, y)) { show_about(g_main_hwnd); return; }
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        if (in_box(g_ui.b_preset[i], x, y)) {
            ui_apply_profile(&g_draft, i);
            close_menus();
            apply_layout();
            return;
        }
    }
    for (int i = 0; i < PT_ROW_COUNT; i++) {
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
    if (g_openRow == PT_OPEN_LANG) { menu_lang_click(x, y); return; }
    if (g_openRow < 0) return;
    int n = pt_menu2_count(g_openRow);
    for (int k = 0; k < n; k++) {
        if (!in_box(g_ui.menu2_items[k], x, y)) continue;
        if (menu2_has_child(g_openRow, k)) {
            g_thirdKind = (g_openRow == PT_ROW_ACTION) ? 2 : (g_openRow == PT_ROW_COLOR ? 1 : 0);
            show_menu3(k);
            return;
        }
        int row = g_openRow;
        ui_apply_menu2(&g_draft, row, k);
        close_menus();
        if (row == PT_ROW_UI_FONT) apply_layout();
        return;
    }
}

static void menu3_click(int x, int y)
{
    if (g_openLevel != 2) return;
    int n = menu3_count();
    for (int k = 0; k < n; k++) {
        if (!in_box(g_ui.menu3_items[k], x, y)) continue;
        if (g_thirdKind == 0) {
            wchar_t wbuf[32];
            if (g_num_edit) GetWindowTextW(g_num_edit, wbuf, 32);
            else wbuf[0] = 0;
            char buf[64];
            WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, buf, sizeof(buf), NULL, NULL);
            int v = 0;
            int min = (g_openRow == PT_ROW_TIME) ? PT_DURATION_MIN : PT_OPACITY_MIN;
            int max = (g_openRow == PT_ROW_TIME) ? PT_DURATION_MAX : PT_OPACITY_MAX;
            if (!ui_parse_custom_int(buf, min, max, &v)) {
                MessageBeep(MB_ICONEXCLAMATION);
                return;
            }
            ui_apply_menu3(&g_draft, g_openRow, 0, k, v);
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
                    unsigned char rgb[3];
                    bytes_from_colorref(cc.rgbResult, rgb);
                    if (k == 1) ui_set_bg(&g_draft, rgb);
                    else ui_set_fg(&g_draft, rgb);
                }
                InvalidateRect(g_menu3_hwnd, NULL, TRUE);
            } else close_menus();
        } else {
            ui_apply_menu3(&g_draft, g_openRow, 2, k, 0);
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
    if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
        if (g_openLevel > 0) close_menus();
        else { g_modal_quit = TRUE; g_modal_done = TRUE; }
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
            if (g_openLevel > 0) close_menus();
            else { g_modal_quit = TRUE; g_modal_done = TRUE; }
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
    refresh_layout();

    wchar_t caption[64];
    swprintf(caption, 64, pt_wstr(PT_ID_APP_TITLE_FMT), PPTCOUNTDOWN_VERSION_WIDE);
    LONG style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT wr = { 0, 0, (int)g_ui.main_w, (int)g_ui.main_h };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    HWND hwnd = CreateWindowExW(0, L"PPTCountdownSettings", caption, style,
                                CW_USEDEFAULT, CW_USEDEFAULT,
                                wr.right - wr.left, wr.bottom - wr.top,
                                NULL, NULL, g_hinst, NULL);
    g_main_hwnd = hwnd;

    g_menu2_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                   L"PPTCountdownMenu", L"", WS_POPUP | WS_BORDER,
                                   0, 0, (int)g_ui.menu2_w, (int)g_ui.menu2_h,
                                   hwnd, NULL, g_hinst, NULL);
    g_menu3_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                   L"PPTCountdownMenu", L"", WS_POPUP | WS_BORDER,
                                   0, 0, (int)g_ui.menu3_w, (int)g_ui.menu3_h,
                                   hwnd, NULL, g_hinst, NULL);
    g_num_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                 WS_CHILD | ES_NUMBER | ES_AUTOHSCROLL,
                                 0, 0, 10, 10, g_menu3_hwnd, (HMENU)ID_EDIT,
                                 g_hinst, NULL);
    set_edit_font();
    ShowWindow(g_num_edit, SW_HIDE);

    RECT rc;
    GetWindowRect(hwnd, &rc);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - (rc.right - rc.left)
              - (int)g_ui.menu2_w - (int)g_ui.menu3_w) / 2;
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
            if (msg.message == WM_KEYDOWN && g_openLevel == 2 && g_thirdKind == 0
                && msg.wParam == VK_RETURN) {
                UiBox b = g_ui.menu3_items[0];
                menu3_click((int)(b.x + b.w / 2), (int)(b.y + b.h / 2));
                continue;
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
    else if (g_modal_ok) { g_settings = g_draft; win_save_config(); }
    return g_modal_ok;
}

static void overlay_memdc_free(void)
{
    if (g_memdc) {
        SelectObject(g_memdc, g_memold);
        DeleteDC(g_memdc);
        g_memdc = NULL;
    }
    if (g_membmp) {
        DeleteObject(g_membmp);
        g_membmp = NULL;
    }
    g_memold = NULL;
    g_mem_w = g_mem_h = 0;
}

static void win_cleanup(void)
{
    overlay_memdc_free();
    win_temp_remove();
    for (int i = 0; i < g_hwnd_count; i++) DestroyWindow(g_hwnd[i]);
    free(g_hwnd);
    g_hwnd = NULL;
    g_hwnd_cap = 0;
    g_hwnd_count = 0;
    safe_release(&g_ppt_app);
    safe_release(&g_wps_app);
    if (g_edit_font) { DeleteObject(g_edit_font); g_edit_font = NULL; }
}

int WINAPI WinMain(HINSTANCE hinst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev; (void)cmd; (void)show;
    g_hinst = hinst;

    HANDLE mutex = CreateMutexW(NULL, TRUE, L"PPTCountdownSingleInstance");
    (void)mutex;
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    core_set_platform(&g_core_ops);
    CoInitialize(NULL);
    win_app_paths();
    win_scan_langs();
    settings_defaults(&g_settings);
    win_load_config();

    if (!show_settings()) {
        win_cleanup();
        CoUninitialize();
        return 0;
    }

    core_init(&g_timer, &g_settings);
    core_start(&g_timer, &g_settings);
    g_core_ops.temp_write(&g_timer.settings);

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

    int last_alpha = -1;
    MSG msg;
    while (g_running) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { g_running = FALSE; break; }
            if (msg.message == WM_HOTKEY) {
                if (msg.wParam == 1) {
                    if (show_settings()) {
                        core_start(&g_timer, &g_settings);
                        g_core_ops.temp_write(&g_timer.settings);
                        rebuild_overlays();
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

        CoreDisplaySig sig;
        bool first = core_sig_first(&g_timer);
        bool changed = false;
        bool vis_changed = core_poll(&g_timer, &sig, &changed);
        g_blink_active = sig.blink_active;
        bool attr_changed = first || sig.opacity != last_alpha;
        last_alpha = sig.opacity;
        if (changed) {
            for (int i = 0; i < g_hwnd_count; i++) {
                if (first || vis_changed) {
                    ShowWindow(g_hwnd[i], sig.show ? SW_SHOWNOACTIVATE : SW_HIDE);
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

        if (g_timer.saw_presenter && !g_core_ops.presenter_exists()) {
            g_running = FALSE;
        }
        Sleep(20);
    }

    win_cleanup();
    CoUninitialize();
    return 0;
}
