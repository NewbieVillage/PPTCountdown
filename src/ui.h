#ifndef PPTCOUNTDOWN_UI_H
#define PPTCOUNTDOWN_UI_H

#include "core.h"
#include "strings.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef _WIN32
#include <wchar.h>
#elif defined(__OBJC__)
@class NSString;
#endif

/* 运行时语言切换与平台字符串包装 */
PtLang pt_lang(void);
void pt_set_lang(PtLang lang);
const char *pt_str(PtStrId id);
#ifdef _WIN32
const wchar_t *pt_wstr(PtStrId id);
#elif defined(__OBJC__)
NSString *pt_nsstr(PtStrId id);
#endif

/* 共享设置菜单模型与行索引 */
#define PT_ROW_TIME        0
#define PT_ROW_COLOR       1
#define PT_ROW_OPACITY     2
#define PT_ROW_EXT         3
#define PT_ROW_UI_FONT     4
#define PT_ROW_TIMER_FONT  5
#define PT_ROW_ACTION      6
#define PT_ROW_COUNT       7
#define PT_DUR_COUNT      6
#define PT_PRESET_COUNT   6
#define PT_OP_COUNT       6
#define PT_ACT_COUNT      3
#define PT_MENU2_MAX      7
#define PT_MENU3_MAX      4
#define PT_PROFILE_COUNT  3

/* 两端一致的悬浮窗基础规格（中号计时字号，Windows px / macOS pt） */
#define PT_OVERLAY_MARGIN    8
#define PT_OVERLAY_H         72

typedef struct {
    unsigned char fg[3];
    PtStrId name;
} PtColorPreset;

const PtColorPreset *pt_presets(void);
int pt_preset_index(const Settings *s);

PtStrId pt_row_title(int row);
void pt_row_value(int row, const Settings *s, char *buf, size_t len);

int pt_menu2_count(int row);
PtStrId pt_menu2_label(int row, int k);
bool pt_menu2_selected(int row, int k, const Settings *s);
bool pt_menu2_has_child(int row, int k);
int pt_menu2_value(int row, int k); /* 时间分钟 / 透明度数值，否则 -1 */

/* third_kind: 0=数字输入(时间/透明度), 1=配色, 2=提示音 */
int pt_menu3_count(int third_kind);
PtStrId pt_menu3_label(int third_kind, int k);

/* 两端共享的数据操作与输入校验 */
bool ui_parse_custom_int(const char *s, int min, int max, int *out);
void ui_apply_menu2(Settings *s, int row, int k);
void ui_apply_menu3(Settings *s, int row, int third_kind, int k, int value);
void ui_set_bg(Settings *s, const unsigned char rgb[3]);
void ui_set_fg(Settings *s, const unsigned char rgb[3]);
double ui_font_scale(const Settings *s);
double ui_timer_font_scale(const Settings *s); /* 小 0.8 / 中 1.0 / 大 1.2 */
void ui_apply_profile(Settings *s, int profile);
int ui_profile_index(const Settings *s);

/* 平台无关的布局度量：平台仅提供字号、标题栏预留宽度和文本宽度测量 */
typedef struct { double x, y, w, h; } UiBox;

typedef struct {
    double font_size;
    double title_extra;                       /* Win: SM_CXSIZE, macOS: 70 */
    double (*text_width)(const char *utf8);   /* 当前字号下 UTF-8 文本宽度 */
} UiMetricsOps;

typedef struct {
    double pad, gap, item_h, row_h, swatch_w, swatch_gap, arrow_w, edit_w;
    double main_w, main_h;
    UiBox rows[PT_ROW_COUNT];
    UiBox b_zh, b_en, b_readme;
    UiBox b_preset[PT_PROFILE_COUNT];
    UiBox b_ok, b_cancel, b_about;
    double menu2_w, menu2_h, menu3_w, menu3_h;
    UiBox menu2_items[PT_MENU2_MAX];
    UiBox menu3_items[PT_MENU3_MAX];
} UiLayout;

void ui_layout(UiLayout *m, const Settings *s, int open_row, int third_kind,
               const UiMetricsOps *ops);
double ui_btn_width(const UiLayout *m, const UiMetricsOps *ops,
                    const char *text, bool swatch, bool arrow);

#endif
