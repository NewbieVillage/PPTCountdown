#ifndef PPTCOUNTDOWN_STRINGS_H
#define PPTCOUNTDOWN_STRINGS_H

/*
 * 平台无关的用户可见文案、选项表与校验范围。
 * 包含本头文件前，各平台定义字符串字面量前缀：
 *   Windows : #define PT_S(s) L##s
 *   macOS   : #define PT_NS_STRINGS 1 / #define PT_S(s) @s
 * 默认按 UTF-8 char * 展开。
 * 切换语言：编译时加 -DLOCALE_EN（默认 zh-CN）。
 */
#ifndef PT_S
#define PT_S(s) (s)
#endif

#if defined(PT_NS_STRINGS)
#define PT_FMT_ABOUT_BODY  PT_S("PPT倒计时\n版本：%s\n%@")
#define PT_FMT_ROW_ACTION  PT_S("%@ · 提示音%@")
#else
#define PT_FMT_ABOUT_BODY  PT_S("PPT倒计时\n版本：%s\n%s")
#define PT_FMT_ROW_ACTION  PT_S("%s · 提示音%s")
#endif

#define PT_DURATION_MIN  1
#define PT_DURATION_MAX  240
#define PT_OPACITY_MIN   0
#define PT_OPACITY_MAX   100

#if defined(LOCALE_EN)

#define PT_STR_APP_NAME          PT_S("PPT Countdown")
#define PT_STR_APP_TITLE_FMT     PT_S("PPT Countdown %s")
#define PT_STR_ABOUT_TITLE       PT_S("About PPT Countdown")
#define PT_STR_ABOUT_BODY        PT_FMT_ABOUT_BODY
#define PT_STR_COPYRIGHT         PT_S("Copyright © 2026 NewbieVillage")
#define PT_STR_OK_ALERT          PT_S("OK")

#define PT_STR_MENU_SETTINGS     PT_S("Settings")
#define PT_STR_MENU_RESET        PT_S("Reset Timer")
#define PT_STR_MENU_EXIT         PT_S("Quit")

#define PT_STR_ROW_FMT           PT_S("%s: %s")
#define PT_STR_ROW_TIME          PT_S("Duration")
#define PT_STR_ROW_COLOR         PT_S("Colors")
#define PT_STR_ROW_OPACITY       PT_S("Opacity")
#define PT_STR_ROW_ACTION        PT_S("End Action")
#define PT_STR_DURATION_FMT      PT_S("%d min")
#define PT_STR_CUSTOM_TRANS_FMT  PT_S("Custom transparent (%d,%d,%d)")
#define PT_STR_CUSTOM_BG_FMT     PT_S("Custom background (%d,%d,%d)")
#define PT_STR_ROW_ACTION_FMT    PT_FMT_ROW_ACTION

#define PT_STR_CUSTOM            PT_S("Custom…")
#define PT_STR_SOUND_PROMPT      PT_S("Sound…")
#define PT_STR_YES               PT_S("Yes")
#define PT_STR_NO                PT_S("No")
#define PT_STR_TRANSPARENT_BG    PT_S("Transparent")
#define PT_STR_PICK_BG           PT_S("Background…")
#define PT_STR_PICK_FG           PT_S("Text color…")
#define PT_STR_DONE              PT_S("Done")
#define PT_STR_CONFIRM_NUM       PT_S("OK")

#define PT_STR_BTN_DEFAULT       PT_S("Defaults")
#define PT_STR_BTN_ABOUT         PT_S("About")
#define PT_STR_BTN_OK            PT_S("Apply")
#define PT_STR_BTN_CANCEL        PT_S("Cancel")

#define PT_DURATIONS(X) \
    X(3,  PT_S("3 min"))  \
    X(5,  PT_S("5 min"))  \
    X(10, PT_S("10 min")) \
    X(15, PT_S("15 min")) \
    X(20, PT_S("20 min")) \
    X(30, PT_S("30 min"))

#define PT_OPACITIES(X) \
    X(0,   PT_S("0"))   \
    X(20,  PT_S("20"))  \
    X(40,  PT_S("40"))  \
    X(60,  PT_S("60"))  \
    X(80,  PT_S("80"))  \
    X(100, PT_S("100"))

#define PT_END_ACTIONS(X) \
    X(PT_S("Exit slideshow")) \
    X(PT_S("Flash reminder")) \
    X(PT_S("Keep counting"))

#define PT_COLOR_PRESETS(X) \
    X(255,255,255, PT_S("White")) \
    X(0,0,0,       PT_S("Black")) \
    X(255,64,64,   PT_S("Red"))   \
    X(0,255,0,     PT_S("Green")) \
    X(255,255,64,  PT_S("Yellow")) \
    X(96,160,255,  PT_S("Blue"))

#else  /* zh-CN（默认） */

#define PT_STR_APP_NAME          PT_S("PPT倒计时")
#define PT_STR_APP_TITLE_FMT     PT_S("PPT倒计时 %s")
#define PT_STR_ABOUT_TITLE       PT_S("关于 PPT倒计时")
#define PT_STR_ABOUT_BODY        PT_FMT_ABOUT_BODY
#define PT_STR_COPYRIGHT         PT_S("版权所有 © 2026 新手村")
#define PT_STR_OK_ALERT          PT_S("好的")

#define PT_STR_MENU_SETTINGS     PT_S("设置")
#define PT_STR_MENU_RESET        PT_S("重置计时")
#define PT_STR_MENU_EXIT         PT_S("退出")

#define PT_STR_ROW_FMT           PT_S("%s：%s")
#define PT_STR_ROW_TIME          PT_S("时间")
#define PT_STR_ROW_COLOR         PT_S("配色")
#define PT_STR_ROW_OPACITY       PT_S("透明度")
#define PT_STR_ROW_ACTION        PT_S("到点动作")
#define PT_STR_DURATION_FMT      PT_S("%d 分钟")
#define PT_STR_CUSTOM_TRANS_FMT  PT_S("自定义透明 (%d,%d,%d)")
#define PT_STR_CUSTOM_BG_FMT     PT_S("自定义背景 (%d,%d,%d)")
#define PT_STR_ROW_ACTION_FMT    PT_FMT_ROW_ACTION

#define PT_STR_CUSTOM            PT_S("自定义…")
#define PT_STR_SOUND_PROMPT      PT_S("提示音…")
#define PT_STR_YES               PT_S("是")
#define PT_STR_NO                PT_S("否")
#define PT_STR_TRANSPARENT_BG    PT_S("透明背景")
#define PT_STR_PICK_BG           PT_S("背景色…")
#define PT_STR_PICK_FG           PT_S("文字色…")
#define PT_STR_DONE              PT_S("完成")
#define PT_STR_CONFIRM_NUM       PT_S("确定")

#define PT_STR_BTN_DEFAULT       PT_S("默认设置")
#define PT_STR_BTN_ABOUT         PT_S("关于")
#define PT_STR_BTN_OK            PT_S("确认修改")
#define PT_STR_BTN_CANCEL        PT_S("取消")

#define PT_DURATIONS(X) \
    X(3,  PT_S("3 分钟"))  \
    X(5,  PT_S("5 分钟"))  \
    X(10, PT_S("10 分钟")) \
    X(15, PT_S("15 分钟")) \
    X(20, PT_S("20 分钟")) \
    X(30, PT_S("30 分钟"))

#define PT_OPACITIES(X) \
    X(0,   PT_S("0"))   \
    X(20,  PT_S("20"))  \
    X(40,  PT_S("40"))  \
    X(60,  PT_S("60"))  \
    X(80,  PT_S("80"))  \
    X(100, PT_S("100"))

#define PT_END_ACTIONS(X) \
    X(PT_S("退出放映")) \
    X(PT_S("闪烁提醒")) \
    X(PT_S("继续计时"))

#define PT_COLOR_PRESETS(X) \
    X(255,255,255, PT_S("白字")) \
    X(0,0,0,       PT_S("黑字")) \
    X(255,64,64,   PT_S("红字")) \
    X(0,255,0,     PT_S("绿字")) \
    X(255,255,64,  PT_S("黄字")) \
    X(96,160,255,  PT_S("蓝字"))

#endif

#endif
