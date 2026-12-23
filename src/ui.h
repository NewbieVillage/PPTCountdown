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

/* 共享设置菜单模型：row 0=时间, 1=配色, 2=透明度, 3=到点动作 */
#define PT_ROW_COUNT      4
#define PT_DUR_COUNT      6
#define PT_PRESET_COUNT   6
#define PT_OP_COUNT       6
#define PT_ACT_COUNT      3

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

#endif
