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
        PT_ID_ROW_TIME, PT_ID_ROW_COLOR, PT_ID_ROW_OPACITY, PT_ID_ROW_ACTION
    };
    if (row < 0 || row >= PT_ROW_COUNT) return PT_ID_ROW_TIME;
    return titles[row];
}

void pt_row_value(int row, const Settings *s, char *buf, size_t len)
{
    if (!buf || len == 0) return;
    switch (row) {
    case 0:
        snprintf(buf, len, pt_str(PT_ID_DURATION_FMT), s->duration_min);
        break;
    case 1: {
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
    case 2:
        snprintf(buf, len, "%d", s->opacity);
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
    return row == 3 ? 4 : 7;
}

PtStrId pt_menu2_label(int row, int k)
{
    if (row == 0) return k < PT_DUR_COUNT ? k_dur_ids[k] : PT_ID_CUSTOM;
    if (row == 1) return k < PT_PRESET_COUNT ? k_presets[k].name : PT_ID_CUSTOM;
    if (row == 2) return k < PT_OP_COUNT ? k_op_ids[k] : PT_ID_CUSTOM;
    return k < PT_ACT_COUNT ? k_act_ids[k] : PT_ID_SOUND_PROMPT;
}

bool pt_menu2_selected(int row, int k, const Settings *s)
{
    if (row == 0) return k < PT_DUR_COUNT && k_durs[k] == s->duration_min;
    if (row == 1) return k < PT_PRESET_COUNT && pt_preset_index(s) == k;
    if (row == 2) return k < PT_OP_COUNT && k_ops[k] == s->opacity;
    return k < PT_ACT_COUNT && (int)s->end_action == k;
}

bool pt_menu2_has_child(int row, int k)
{
    return (row < 3 && k == 6) || (row == 3 && k == 3);
}

int pt_menu2_value(int row, int k)
{
    if (row == 0 && k < PT_DUR_COUNT) return k_durs[k];
    if (row == 2 && k < PT_OP_COUNT) return k_ops[k];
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
