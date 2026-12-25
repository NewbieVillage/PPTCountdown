#ifndef PPTCOUNTDOWN_STRINGS_H
#define PPTCOUNTDOWN_STRINGS_H

#include "version.h"

/*
 * 平台无关的用户可见文案与选项表，运行时可切换 zh-CN / EN。
 * 所有字符串为 UTF-8 char *；Windows 通过 pt_wstr() 转为宽字符串，
 * macOS 通过 pt_nsstr() 转为 NSString。格式串统一使用 %s / %d。
 */
#define PT_STRING_LIST(X) \
    X(APP_NAME,           PPTCOUNTDOWN_APP_NAME_ZH, "PPT Countdown") \
    X(APP_TITLE_FMT,      PPTCOUNTDOWN_APP_NAME_ZH " %s", "PPT Countdown %s") \
    X(ABOUT_TITLE,        "关于 " PPTCOUNTDOWN_APP_NAME_ZH, "About PPT Countdown") \
    X(ABOUT_BODY_FMT,     PPTCOUNTDOWN_APP_NAME_ZH "\n版本：%s\n%s", "PPT Countdown\nVersion: %s\n%s") \
    X(GITHUB_LABEL,       "GitHub：", "GitHub: ") \
    X(COPYRIGHT,          PPTCOUNTDOWN_COPYRIGHT, "Copyright © 2026 NewbieVillage") \
    X(OK_ALERT,           "好的", "OK") \
    X(MENU_SETTINGS,      "设置", "Settings") \
    X(MENU_RESET,         "重新开始", "Restart") \
    X(MENU_EXIT,          "退出", "Exit") \
    X(ROW_FMT,            "%s：%s", "%s: %s") \
    X(ROW_TIME,           "时间", "Duration") \
    X(ROW_COLOR,          "配色", "Colors") \
    X(ROW_OPACITY,        "透明度", "Opacity") \
    X(ROW_ACTION,         "到点动作", "End Action") \
    X(ROW_EXT,            "扩展屏显示", "Extended Display") \
    X(EXT_ON,             "开", "On") \
    X(EXT_OFF,            "关", "Off") \
    X(ROW_FONT,           "设置窗口字号", "Settings Font Size") \
    X(ROW_TIMER_FONT,     "计时字号", "Timer Font Size") \
    X(FONT_SMALL,         "小", "Small") \
    X(FONT_MEDIUM,        "中", "Medium") \
    X(FONT_LARGE,         "大", "Large") \
    X(ROW_TIME_FMT,       "%d 分钟（1–240）", "%d min (1–240)") \
    X(ROW_OPACITY_FMT,    "%d（0–100）", "%d (0–100)") \
    X(DURATION_FMT,       "%d 分钟", "%d min") \
    X(CUSTOM_TRANS_FMT,   "自定义透明 (%d,%d,%d)", "Custom transparent (%d,%d,%d)") \
    X(CUSTOM_BG_FMT,      "自定义背景 (%d,%d,%d)", "Custom background (%d,%d,%d)") \
    X(ROW_ACTION_FMT,     "%s · 提示音%s", "%s · Sound %s") \
    X(CUSTOM,             "自定义…", "Custom…") \
    X(SOUND_PROMPT,       "提示音", "Sound") \
    X(SOUND_ON,           "开", "On") \
    X(SOUND_OFF,          "关", "Off") \
    X(YES,                "是", "Yes") \
    X(NO,                 "否", "No") \
    X(TRANSPARENT_BG,     "透明背景", "Transparent") \
    X(PICK_BG,            "背景色…", "Background…") \
    X(PICK_FG,            "文字色…", "Text color…") \
    X(DONE,               "完成", "Done") \
    X(CONFIRM_NUM,        "确定", "OK") \
    X(BTN_PROFILE_GENTLE, "温和", "Gentle") \
    X(BTN_PROFILE_SELF,   "自用", "Self") \
    X(BTN_PROFILE_STRICT, "强制", "Strict") \
    X(BTN_ABOUT,          "关于", "About") \
    X(BTN_OK,             "确认", "Confirm") \
    X(BTN_SAVE,           "保存", "Save") \
    X(BTN_EXIT,           "退出", "Exit") \
    X(BTN_ZH,             "中文", "中文") \
    X(BTN_EN,             "EN", "EN") \
    X(BTN_README,         "说明", "Readme") \
    X(BTN_OTHER,          "其他", "Other") \
    X(LANG_NONE,          "暂无语言文件", "No language files") \
    X(LANG_CHOOSE_DIR,    "选择语言目录", "Choose Language Folder") \
    X(LANG_DOWNLOAD,      "下载所需语言", "Download Languages") \
    X(DUR_3,  "3 分钟",  "3 min") \
    X(DUR_5,  "5 分钟",  "5 min") \
    X(DUR_10, "10 分钟", "10 min") \
    X(DUR_15, "15 分钟", "15 min") \
    X(DUR_20, "20 分钟", "20 min") \
    X(DUR_30, "30 分钟", "30 min") \
    X(OP_0,   "0",   "0") \
    X(OP_20,  "20",  "20") \
    X(OP_40,  "40",  "40") \
    X(OP_60,  "60",  "60") \
    X(OP_80,  "80",  "80") \
    X(OP_100, "100", "100") \
    X(ACT_EXIT,     "退出放映", "Exit slideshow") \
    X(ACT_BLINK,    "闪烁提醒", "Flash reminder") \
    X(ACT_NEGATIVE, "继续计时", "Keep counting") \
    X(COLOR_WHITE,  "白字", "White") \
    X(COLOR_BLACK,  "黑字", "Black") \
    X(COLOR_RED,    "红字", "Red") \
    X(COLOR_GREEN,  "绿字", "Green") \
    X(COLOR_YELLOW, "黄字", "Yellow") \
    X(COLOR_BLUE,   "蓝字", "Blue")

#define PT_DURATION_MIN  1
#define PT_DURATION_MAX  240
#define PT_OPACITY_MIN   0
#define PT_OPACITY_MAX   100

#define PT_DURATION_VALUES(X) \
    X(3,  DUR_3)  X(5,  DUR_5)  X(10, DUR_10) \
    X(15, DUR_15) X(20, DUR_20) X(30, DUR_30)

#define PT_OPACITY_VALUES(X) \
    X(0, OP_0) X(20, OP_20) X(40, OP_40) \
    X(60, OP_60) X(80, OP_80) X(100, OP_100)

#define PT_END_ACTION_VALUES(X) \
    X(ACT_EXIT) X(ACT_BLINK) X(ACT_NEGATIVE)

#define PT_COLOR_PRESET_VALUES(X) \
    X(255,255,255, COLOR_WHITE)  \
    X(0,0,0,       COLOR_BLACK)  \
    X(255,64,64,   COLOR_RED)    \
    X(0,255,0,     COLOR_GREEN)  \
    X(255,255,64,  COLOR_YELLOW) \
    X(96,160,255,  COLOR_BLUE)

typedef enum {
#define PT_STR_ENUM(id, zh, en) PT_ID_##id,
    PT_STRING_LIST(PT_STR_ENUM)
#undef PT_STR_ENUM
    PT_STR_COUNT
} PtStrId;

typedef enum {
    PT_LANG_ZH = 0,
    PT_LANG_EN = 1,
    PT_LANG_EXT = 2,
    PT_LANG_COUNT = 3
} PtLang;

#endif
