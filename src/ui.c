#include "ui.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#endif

static PtLang g_lang = PT_LANG_ZH;

#ifdef _WIN32
static wchar_t g_wstr_cache[PT_STR_COUNT][160];
static bool g_wstr_ready[PT_STR_COUNT];
#endif

PtLang pt_lang(void) { return g_lang; }

void pt_set_lang(PtLang lang)
{
    g_lang = (lang == PT_LANG_EN) ? PT_LANG_EN : PT_LANG_ZH;
#ifdef _WIN32
    memset(g_wstr_ready, 0, sizeof(g_wstr_ready));
#endif
}

const char *pt_str(PtStrId id)
{
    static const char *const names[PT_STR_COUNT][2] = {
#define PT_STR_ENTRY(id, zh, en) { zh, en },
        PT_STRING_LIST(PT_STR_ENTRY)
#undef PT_STR_ENTRY
    };
    if (id < 0 || id >= PT_STR_COUNT) return "";
    return names[id][g_lang];
}

#ifdef _WIN32
const wchar_t *pt_wstr(PtStrId id)
{
    if (id < 0 || id >= PT_STR_COUNT) return L"";
    if (g_wstr_ready[id]) return g_wstr_cache[id];
    g_wstr_cache[id][0] = 0;
    MultiByteToWideChar(CP_UTF8, 0, pt_str(id), -1,
                        g_wstr_cache[id], 160);
    g_wstr_cache[id][159] = 0;
    g_wstr_ready[id] = true;
    return g_wstr_cache[id];
}
#endif

static const PtColorPreset k_presets[PT_PRESET_COUNT] = {
#define PT_PRESET_ITEM(r, g, b, id) {{r, g, b}, PT_ID_##id},
    PT_COLOR_PRESET_VALUES(PT_PRESET_ITEM)
#undef PT_PRESET_ITEM
};

static const int k_durs[PT_DUR_COUNT] = {
#define PT_DUR_VAL(v, id) v,
    PT_DURATION_VALUES(PT_DUR_VAL)
#undef PT_DUR_VAL
};
static const PtStrId k_dur_ids[PT_DUR_COUNT] = {
#define PT_DUR_ID(v, id) PT_ID_##id,
    PT_DURATION_VALUES(PT_DUR_ID)
#undef PT_DUR_ID
};

static const int k_ops[PT_OP_COUNT] = {
#define PT_OP_VAL(v, id) v,
    PT_OPACITY_VALUES(PT_OP_VAL)
#undef PT_OP_VAL
};
static const PtStrId k_op_ids[PT_OP_COUNT] = {
#define PT_OP_ID(v, id) PT_ID_##id,
    PT_OPACITY_VALUES(PT_OP_ID)
#undef PT_OP_ID
};

static const PtStrId k_act_ids[PT_ACT_COUNT] = {
#define PT_ACT_ID(id) PT_ID_##id,
    PT_END_ACTION_VALUES(PT_ACT_ID)
#undef PT_ACT_ID
};

const PtColorPreset *pt_presets(void) { return k_presets; }

int pt_preset_index(const Settings *s)
{
    if (!s->transparent_bg) return PT_PRESET_COUNT;
    for (int i = 0; i < PT_PRESET_COUNT; i++) {
        if (memcmp(k_presets[i].fg, s->fg, 3) == 0) return i;
    }
    return PT_PRESET_COUNT;
}

PtStrId pt_row_title(int row)
{
    static const PtStrId titles[PT_ROW_COUNT] = {
        PT_ID_ROW_TIME, PT_ID_ROW_COLOR, PT_ID_ROW_OPACITY,
        PT_ID_ROW_EXT, PT_ID_ROW_FONT, PT_ID_ROW_TIMER_FONT, PT_ID_ROW_ACTION
    };
    if (row < 0 || row >= PT_ROW_COUNT) return PT_ID_ROW_TIME;
    return titles[row];
}

void pt_row_value(int row, const Settings *s, char *buf, size_t len)
{
    if (!buf || len == 0) return;
    switch (row) {
    case PT_ROW_TIME:
        snprintf(buf, len, pt_str(PT_ID_ROW_TIME_FMT), s->duration_min);
        break;
    case PT_ROW_COLOR: {
        int p = pt_preset_index(s);
        if (p < PT_PRESET_COUNT) snprintf(buf, len, "%s", pt_str(k_presets[p].name));
        else if (s->transparent_bg)
            snprintf(buf, len, pt_str(PT_ID_CUSTOM_TRANS_FMT),
                     s->fg[0], s->fg[1], s->fg[2]);
        else
            snprintf(buf, len, pt_str(PT_ID_CUSTOM_BG_FMT),
                     s->bg[0], s->bg[1], s->bg[2]);
        break;
    }
    case PT_ROW_OPACITY:
        snprintf(buf, len, pt_str(PT_ID_ROW_OPACITY_FMT), s->opacity);
        break;
    case PT_ROW_EXT:
        snprintf(buf, len, "%s", pt_str(s->show_ext ? PT_ID_EXT_ON : PT_ID_EXT_OFF));
        break;
    case PT_ROW_UI_FONT:
        snprintf(buf, len, "%s", pt_str((PtStrId)(PT_ID_FONT_SMALL + (int)s->font_size)));
        break;
    case PT_ROW_TIMER_FONT:
        snprintf(buf, len, "%s", pt_str((PtStrId)(PT_ID_FONT_SMALL + (int)s->timer_font_size)));
        break;
    default:
        snprintf(buf, len, pt_str(PT_ID_ROW_ACTION_FMT),
                 pt_str(k_act_ids[(int)s->end_action]),
                 pt_str(s->sound_on ? PT_ID_SOUND_ON : PT_ID_SOUND_OFF));
        break;
    }
}

int pt_menu2_count(int row)
{
    if (row == PT_ROW_EXT) return 2;
    if (row == PT_ROW_UI_FONT || row == PT_ROW_TIMER_FONT) return 3;
    if (row == PT_ROW_ACTION) return 4;
    return 7;
}

PtStrId pt_menu2_label(int row, int k)
{
    if (row == PT_ROW_TIME) return k < PT_DUR_COUNT ? k_dur_ids[k] : PT_ID_CUSTOM;
    if (row == PT_ROW_COLOR) return k < PT_PRESET_COUNT ? k_presets[k].name : PT_ID_CUSTOM;
    if (row == PT_ROW_OPACITY) return k < PT_OP_COUNT ? k_op_ids[k] : PT_ID_CUSTOM;
    if (row == PT_ROW_EXT) return k == 0 ? PT_ID_EXT_ON : PT_ID_EXT_OFF;
    if (row == PT_ROW_UI_FONT || row == PT_ROW_TIMER_FONT)
        return (PtStrId)(PT_ID_FONT_SMALL + k);
    return k < PT_ACT_COUNT ? k_act_ids[k] : PT_ID_SOUND_PROMPT;
}

bool pt_menu2_selected(int row, int k, const Settings *s)
{
    if (row == PT_ROW_TIME) return k < PT_DUR_COUNT && k_durs[k] == s->duration_min;
    if (row == PT_ROW_COLOR) return k < PT_PRESET_COUNT && pt_preset_index(s) == k;
    if (row == PT_ROW_OPACITY) return k < PT_OP_COUNT && k_ops[k] == s->opacity;
    if (row == PT_ROW_EXT) return s->show_ext == (k == 0);
    if (row == PT_ROW_UI_FONT) return (int)s->font_size == k;
    if (row == PT_ROW_TIMER_FONT) return (int)s->timer_font_size == k;
    return k < PT_ACT_COUNT && (int)s->end_action == k;
}

bool pt_menu2_has_child(int row, int k)
{
    return (row < PT_ROW_EXT && k == 6) || (row == PT_ROW_ACTION && k == 3);
}

int pt_menu2_value(int row, int k)
{
    if (row == PT_ROW_TIME && k < PT_DUR_COUNT) return k_durs[k];
    if (row == PT_ROW_OPACITY && k < PT_OP_COUNT) return k_ops[k];
    return -1;
}

int pt_menu3_count(int third_kind)
{
    if (third_kind == 0) return 1;
    if (third_kind == 1) return 4;
    return 2;
}

PtStrId pt_menu3_label(int third_kind, int k)
{
    if (third_kind == 1) {
        static const PtStrId labels[4] = {
            PT_ID_TRANSPARENT_BG, PT_ID_PICK_BG, PT_ID_PICK_FG, PT_ID_DONE
        };
        return labels[k];
    }
    return k == 0 ? PT_ID_SOUND_ON : PT_ID_SOUND_OFF;
}

/* ---------- 两端共享的数据操作与输入校验 ---------- */

bool ui_parse_custom_int(const char *s, int min, int max, int *out)
{
    if (!s || !*s || strlen(s) > 3) return false;
    int v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') return false;
        v = v * 10 + (*p - '0');
    }
    if (v < min || v > max) return false;
    *out = v;
    return true;
}

void ui_apply_menu2(Settings *s, int row, int k)
{
    int val = pt_menu2_value(row, k);
    if (row == PT_ROW_TIME) s->duration_min = val;
    else if (row == PT_ROW_COLOR) {
        s->transparent_bg = true;
        memcpy(s->fg, pt_presets()[k].fg, 3);
    } else if (row == PT_ROW_OPACITY) s->opacity = val;
    else if (row == PT_ROW_EXT) s->show_ext = (k == 0);
    else if (row == PT_ROW_UI_FONT) s->font_size = (FontSize)k;
    else if (row == PT_ROW_TIMER_FONT) s->timer_font_size = (FontSize)k;
    else s->end_action = (EndAction)k;
}

void ui_apply_menu3(Settings *s, int row, int third_kind, int k, int value)
{
    if (third_kind == 0) {
        if (row == PT_ROW_TIME) s->duration_min = value;
        else s->opacity = value;
    } else if (third_kind == 1) {
        if (k == 0) s->transparent_bg = true;
        /* k == 1 / 2 由平台取色器回调 ui_set_bg / ui_set_fg */
    } else {
        s->sound_on = (k == 0);
    }
}

void ui_set_bg(Settings *s, const unsigned char rgb[3])
{
    memcpy(s->bg, rgb, 3);
    s->transparent_bg = false;
}

void ui_set_fg(Settings *s, const unsigned char rgb[3])
{
    memcpy(s->fg, rgb, 3);
}

double ui_font_scale(const Settings *s)
{
    if (s->font_size == FONT_SMALL) return 1.0;
    if (s->font_size == FONT_LARGE) return 2.0;
    return 1.5;
}

double ui_timer_font_scale(const Settings *s)
{
    if (s->timer_font_size == FONT_SMALL) return 0.8;
    if (s->timer_font_size == FONT_LARGE) return 1.2;
    return 1.0;
}

void ui_apply_profile(Settings *s, int profile)
{
    settings_defaults(s);
    if (profile == 1) {
        s->show_ext = false;
        s->sound_on = false;
        s->end_action = END_NEGATIVE;
    } else if (profile == 2) {
        s->show_ext = true;
        s->sound_on = true;
        s->end_action = END_EXIT_SHOW;
    }
}

int ui_profile_index(const Settings *s)
{
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        Settings p;
        ui_apply_profile(&p, i);
        if (p.duration_min == s->duration_min &&
            memcmp(p.bg, s->bg, 3) == 0 && memcmp(p.fg, s->fg, 3) == 0 &&
            p.transparent_bg == s->transparent_bg && p.opacity == s->opacity &&
            p.end_action == s->end_action && p.sound_on == s->sound_on &&
            p.show_ext == s->show_ext && p.font_size == s->font_size &&
            p.timer_font_size == s->timer_font_size) return i;
    }
    return -1;
}

/* ---------- 两端共享的布局度量 ---------- */

static UiBox ui_box(double x, double y, double w, double h)
{
    UiBox b = { x, y, w, h };
    return b;
}

double ui_btn_width(const UiLayout *m, const UiMetricsOps *ops,
                    const char *text, bool swatch, bool arrow)
{
    double w = ops->text_width(text) + 2 * m->pad + 2;
    if (swatch) w += m->swatch_w + m->swatch_gap;
    if (arrow) w += m->arrow_w;
    return w;
}

void ui_layout(UiLayout *m, const Settings *s, int open_row, int third_kind,
               const UiMetricsOps *ops)
{
    double f = ops->font_size;
    m->pad = f * 0.4;
    m->gap = f * 0.2;
    if (m->gap < 2.0) m->gap = 2.0;
    m->item_h = f + 2 * m->gap + 2;
    m->row_h = m->item_h + m->gap / 2;
    m->swatch_w = f * 0.85;
    m->swatch_gap = m->pad / 2;
    m->arrow_w = f * 0.7;
    m->edit_w = ops->text_width("888") + 14; /* 最多 3 位数字 + 边框留白 */

    char buf[128], line[160];
    double need = 0;
    for (int i = 0; i < PT_ROW_COUNT; i++) {
        pt_row_value(i, s, buf, sizeof(buf));
        snprintf(line, sizeof(line), pt_str(PT_ID_ROW_FMT),
                 pt_str(pt_row_title(i)), buf);
        double w = ui_btn_width(m, ops, line, false, false);
        if (w > need) need = w;
    }
    double wp[PT_PROFILE_COUNT];
    double preset_total = 0;
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        wp[i] = ui_btn_width(m, ops,
                             pt_str((PtStrId)(PT_ID_BTN_PROFILE_GENTLE + i)),
                             false, false);
        preset_total += wp[i];
    }
    preset_total += (PT_PROFILE_COUNT - 1) * m->gap;
    if (preset_total > need) need = preset_total;
    double w_ok = ui_btn_width(m, ops, pt_str(PT_ID_BTN_OK), false, false);
    double w_exit = ui_btn_width(m, ops, pt_str(PT_ID_BTN_EXIT), false, false);
    double w_about = ui_btn_width(m, ops, pt_str(PT_ID_BTN_ABOUT), false, false);
    double bottom = w_ok + w_exit + w_about + 2 * m->gap;
    if (bottom > need) need = bottom;
    double wz = ui_btn_width(m, ops, pt_str(PT_ID_BTN_ZH), false, false);
    double we = ui_btn_width(m, ops, pt_str(PT_ID_BTN_EN), false, false);
    double wr = ui_btn_width(m, ops, pt_str(PT_ID_BTN_README), false, false);
    double lang = wz + we + wr + 2 * m->gap;
    if (lang > need) need = lang;
    double cap_min = 80 + ops->title_extra + 2 * m->pad;
    if (cap_min > need) need = cap_min;
    m->main_w = need + 2 * m->pad;

    double y = m->pad;
    double lang_x = (m->main_w - lang) / 2;
    m->b_zh = ui_box(lang_x, y, wz, m->item_h);
    m->b_en = ui_box(lang_x + wz + m->gap, y, we, m->item_h);
    m->b_readme = ui_box(lang_x + wz + we + 2 * m->gap, y, wr, m->item_h);
    y += m->item_h + m->gap;

    for (int i = 0; i < PT_ROW_COUNT; i++) {
        m->rows[i] = ui_box(m->pad, y, m->main_w - 2 * m->pad, m->row_h);
        y += m->row_h + m->gap;
    }

    double avail = m->main_w - 2 * m->pad - (PT_PROFILE_COUNT - 1) * m->gap;
    double total = wp[0] + wp[1] + wp[2];
    if (total > avail) {
        for (int i = 0; i < PT_PROFILE_COUNT; i++) wp[i] = wp[i] * avail / total;
        wp[PT_PROFILE_COUNT - 1] = avail - wp[0] - wp[1];
    } else {
        double extra = (avail - total) / PT_PROFILE_COUNT;
        for (int i = 0; i < PT_PROFILE_COUNT; i++) wp[i] += extra;
        wp[PT_PROFILE_COUNT - 1] = avail - wp[0] - wp[1];
    }
    double px = m->pad;
    for (int i = 0; i < PT_PROFILE_COUNT; i++) {
        m->b_preset[i] = ui_box(px, y, wp[i], m->item_h);
        px += wp[i] + m->gap;
    }
    y += m->item_h + m->gap;

    avail = m->main_w - 2 * m->pad - 2 * m->gap;
    total = w_ok + w_exit + w_about;
    if (total > avail) {
        w_ok = w_ok * avail / total;
        w_exit = w_exit * avail / total;
        w_about = avail - w_ok - w_exit;
    } else {
        double extra = (avail - total) / 3;
        w_ok += extra; w_exit += extra; w_about = avail - w_ok - w_exit;
    }
    m->b_ok = ui_box(m->pad, y, w_ok, m->item_h);
    m->b_cancel = ui_box(m->b_ok.x + w_ok + m->gap, y, w_exit, m->item_h);
    m->b_about = ui_box(m->b_cancel.x + w_exit + m->gap, y, w_about, m->item_h);
    m->main_h = y + m->item_h + m->pad;

    int n2 = open_row >= 0 ? pt_menu2_count(open_row) : 0;
    double m2w = 0;
    if (open_row >= 0) {
        for (int k = 0; k < n2; k++) {
            bool child = pt_menu2_has_child(open_row, k);
            snprintf(line, sizeof(line), "%s%s",
                     pt_str(pt_menu2_label(open_row, k)), child ? " ▸" : "");
            double w = ui_btn_width(m, ops, line,
                open_row == PT_ROW_COLOR && k < PT_PRESET_COUNT, child);
            if (w > m2w) m2w = w;
        }
        m->menu2_h = 2 * m->pad + n2 * m->item_h + (n2 - 1) * m->gap
                     + (open_row == PT_ROW_ACTION ? m->gap + 2 : 0);
    } else m->menu2_h = 0;
    m->menu2_w = m2w + 2 * m->pad;
    for (int k = 0; k < n2; k++) {
        m->menu2_items[k] = ui_box(m->pad, m->pad + k * (m->item_h + m->gap),
                                   m2w, m->item_h);
    }

    int n3 = pt_menu3_count(third_kind);
    double m3w = 0;
    if (third_kind == 0) {
        m3w = m->edit_w + m->gap +
              ui_btn_width(m, ops, pt_str(PT_ID_CONFIRM_NUM), false, false);
    } else {
        for (int k = 0; k < n3; k++) {
            double w = ui_btn_width(m, ops, pt_str(pt_menu3_label(third_kind, k)),
                                    false, false);
            if (w > m3w) m3w = w;
        }
    }
    m->menu3_w = m3w + 2 * m->pad;
    m->menu3_h = 2 * m->pad + n3 * m->item_h + (n3 - 1) * m->gap;
    for (int k = 0; k < n3; k++) {
        UiBox b = ui_box(m->pad, m->pad + k * (m->item_h + m->gap), m3w, m->item_h);
        if (third_kind == 0 && k == 0) {
            double cw = ui_btn_width(m, ops, pt_str(PT_ID_CONFIRM_NUM), false, false);
            b.x = m->menu3_w - m->pad - cw;
            b.w = cw;
        }
        m->menu3_items[k] = b;
    }
}
