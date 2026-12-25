#include "core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CorePlatform g_ops;

void core_set_platform(const CorePlatform *ops)
{
    if (ops) g_ops = *ops;
}

const CorePlatform *core_platform(void)
{
    return &g_ops;
}

int64_t core_now_ms(void)
{
    return g_ops.now_ms ? g_ops.now_ms() : 0;
}

void settings_defaults(Settings *s)
{
    s->duration_min = 5;
    s->bg[0] = 0; s->bg[1] = 0; s->bg[2] = 0;
    s->fg[0] = 0; s->fg[1] = 255; s->fg[2] = 0;
    s->transparent_bg = true;
    s->opacity = 100;
    s->end_action = END_BLINK;
    s->sound_on = false;
    s->show_ext = true;
    s->font_size = FONT_MEDIUM;
    s->timer_font_size = FONT_MEDIUM;
    s->save_config = false;
}

void core_init(TimerCore *tc, const Settings *s)
{
    settings_defaults(&tc->settings);
    if (s) tc->settings = *s;
    tc->state = ST_SETUP;
    tc->paused = false;
    tc->negative_mode = false;
    tc->deadline_ms = 0;
    tc->paused_remaining_ms = 0;
    tc->zero_ms = 0;
    tc->last_display_ms = 0;
    beepseq_clear(&tc->beepseq);
    tc->saw_presenter = false;
    tc->last_show = true;
    tc->sig_valid = false;
    memset(&tc->last_sig, 0, sizeof(tc->last_sig));
}

void core_start(TimerCore *tc, const Settings *s)
{
    tc->settings = *s;
    tc->state = ST_READY;
    tc->paused = false;
    tc->negative_mode = false;
    tc->deadline_ms = 0;
    tc->paused_remaining_ms = 0;
    tc->zero_ms = 0;
    beepseq_clear(&tc->beepseq);
}

void core_reset(TimerCore *tc)
{
    tc->state = ST_READY;
    tc->paused = false;
    tc->negative_mode = false;
    tc->deadline_ms = 0;
    tc->paused_remaining_ms = 0;
    tc->zero_ms = 0;
    beepseq_clear(&tc->beepseq);
}

static void core_reach_zero(TimerCore *tc, int64_t now)
{
    tc->zero_ms = now;
    if (tc->settings.end_action == END_EXIT_SHOW) {
        if (g_ops.exit_slideshow) g_ops.exit_slideshow();
        tc->state = ST_STOPPED;
    } else if (tc->settings.end_action == END_BLINK) {
        tc->state = ST_BLINK;
    } else {
        tc->state = ST_NEGATIVE;
        tc->negative_mode = true;
    }
    tc->paused = false;
}

bool core_tick(TimerCore *tc, bool slideshow_active, bool foreground)
{
    int64_t now = core_now_ms();
    switch (tc->state) {
    case ST_SETUP:
    case ST_BLINK:
    case ST_STOPPED:
        return false;

    case ST_READY:
        if (slideshow_active && foreground) {
            tc->state = ST_RUNNING;
            tc->deadline_ms = now + (int64_t)tc->settings.duration_min * 60000;
            tc->paused = false;
            tc->negative_mode = false;
        }
        return false;

    case ST_RUNNING:
        if (!foreground || !slideshow_active) {
            tc->paused_remaining_ms = tc->deadline_ms - now;
            if (tc->paused_remaining_ms < 0) tc->paused_remaining_ms = 0;
            tc->paused = true;
            tc->state = ST_PAUSED;
            return false;
        }
        if (now >= tc->deadline_ms) {
            core_reach_zero(tc, now);
            return true;
        }
        return false;

    case ST_PAUSED:
        if (!foreground || !slideshow_active) return false;
        if (tc->negative_mode) {
            int64_t consumed = 600000 - tc->paused_remaining_ms;
            if (consumed < 0) consumed = 0;
            tc->zero_ms = now - consumed;
            tc->state = ST_NEGATIVE;
        } else {
            tc->deadline_ms = now + tc->paused_remaining_ms;
            tc->state = ST_RUNNING;
        }
        tc->paused = false;
        return false;

    case ST_NEGATIVE:
        if (!foreground || !slideshow_active) {
            int64_t consumed = now - tc->zero_ms;
            if (consumed < 0) consumed = 0;
            if (consumed > 600000) consumed = 600000;
            tc->paused_remaining_ms = 600000 - consumed;
            tc->paused = true;
            tc->state = ST_PAUSED;
            return false;
        }
        if (now - tc->zero_ms >= 600000) {
            tc->state = ST_STOPPED;
        }
        return false;
    }
    return false;
}

int core_seconds(const TimerCore *tc)
{
    int64_t now = core_now_ms();
    switch (tc->state) {
    case ST_READY:
        return tc->settings.duration_min * 60;
    case ST_RUNNING:
        if (!tc->negative_mode) {
            int64_t rem = tc->deadline_ms - now;
            if (rem < 0) rem = 0;
            return (int)((rem + 999) / 1000);
        }
        return -(int)((now - tc->zero_ms) / 1000);
    case ST_PAUSED:
        if (!tc->negative_mode) {
            int64_t rem = tc->paused_remaining_ms;
            if (rem < 0) rem = 0;
            return (int)((rem + 999) / 1000);
        }
        return -(int)((600000 - tc->paused_remaining_ms) / 1000);
    case ST_NEGATIVE:
        return -(int)((now - tc->zero_ms) / 1000);
    case ST_STOPPED:
        if (tc->negative_mode) return -600;
        return 0;
    case ST_BLINK:
    case ST_SETUP:
    default:
        return 0;
    }
}

void core_format(const TimerCore *tc, char *buf, size_t len)
{
    int sec = core_seconds(tc);
    if (sec < 0) {
        int v = -sec;
        snprintf(buf, len, "-%02d:%02d", v / 60, v % 60);
    } else if (sec >= 3600) {
        snprintf(buf, len, "%d:%02d:%02d", sec / 3600, (sec % 3600) / 60, sec % 60);
    } else {
        snprintf(buf, len, "%02d:%02d", sec / 60, sec % 60);
    }
}

#define PT_BEEP_COUNT      3
#define PT_BEEP_INTERVAL_MS 1000

void beepseq_start(BeepSeq *b, bool sound_on)
{
    beepseq_clear(b);
    if (!sound_on) return;
    /* 到点响 3 声「叮～」，间隔 1 秒，替代原来的 3 组 × 3 声短促蜂鸣 */
    if (g_ops.beep_seq) {
        g_ops.beep_seq(PT_BEEP_COUNT, PT_BEEP_INTERVAL_MS);
        return;
    }
    b->start_ms = core_now_ms();
    b->fired = 0;
}

void beepseq_clear(BeepSeq *b)
{
    b->start_ms = 0;
    b->fired = PT_BEEP_COUNT;
}

void beepseq_poll(BeepSeq *b)
{
    if (b->fired >= PT_BEEP_COUNT) return;
    int64_t elapsed = core_now_ms() - b->start_ms;
    if (elapsed < 0) return;
    int target = (int)(elapsed / PT_BEEP_INTERVAL_MS);
    if (target < b->fired) return;
    if (target >= PT_BEEP_COUNT) target = PT_BEEP_COUNT - 1;
    /* 每次轮询最多响一声；若主线程曾被阻塞，跳过已错过的拍点，避免连发互相打断 */
    b->fired = target + 1;
    if (g_ops.beep) g_ops.beep();
}

bool core_poll(TimerCore *tc, CoreDisplaySig *sig, bool *changed)
{
    bool foreground = g_ops.foreground ? g_ops.foreground() : false;
    bool running = g_ops.slideshow_active ? g_ops.slideshow_active() : false;
    if (running) tc->saw_presenter = true;

    if (core_tick(tc, running, foreground))
        beepseq_start(&tc->beepseq, tc->settings.sound_on);
    beepseq_poll(&tc->beepseq);

    bool blinking = (tc->state == ST_BLINK && running);
    bool show = !blinking || ((core_now_ms() / 500) % 2 == 0);
    bool vis_changed = (show != tc->last_show);
    tc->last_show = show;

    memset(sig, 0, sizeof(*sig));
    core_format(tc, sig->text, sizeof(sig->text));
    sig->opacity = tc->settings.opacity;
    sig->transparent = tc->settings.transparent_bg || blinking;
    sig->blink_active = blinking;
    sig->show = show;
    memcpy(sig->fg, tc->settings.fg, 3);
    memcpy(sig->bg, tc->settings.bg, 3);

    bool first = !tc->sig_valid;
    *changed = first || memcmp(sig, &tc->last_sig, sizeof(*sig)) != 0;
    if (*changed) {
        tc->last_sig = *sig;
        tc->sig_valid = true;
    }
    return vis_changed;
}

bool core_sig_first(const TimerCore *tc)
{
    return !tc->sig_valid;
}

void core_serialize_settings(const Settings *s, char *buf, size_t len)
{
    snprintf(buf, len,
             "duration=%d\n"
             "bg=%d,%d,%d\n"
             "fg=%d,%d,%d\n"
             "transparent=%d\n"
             "opacity=%d\n"
             "action=%d\n"
             "sound=%d\n"
             "ext=%d\n"
             "font=%d\n"
             "tfont=%d\n"
             "save=%d\n",
             s->duration_min,
             s->bg[0], s->bg[1], s->bg[2],
             s->fg[0], s->fg[1], s->fg[2],
             s->transparent_bg ? 1 : 0,
             s->opacity,
             (int)s->end_action,
             s->sound_on ? 1 : 0,
             s->show_ext ? 1 : 0,
             (int)s->font_size,
             (int)s->timer_font_size,
             s->save_config ? 1 : 0);
}

static bool parse_rgb(const char *val, unsigned char out[3])
{
    int r, g, b;
    if (sscanf(val, "%d,%d,%d", &r, &g, &b) != 3) return false;
    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) return false;
    out[0] = (unsigned char)r;
    out[1] = (unsigned char)g;
    out[2] = (unsigned char)b;
    return true;
}

bool core_parse_settings(const char *text, Settings *s,
                         char *lang_out, size_t lang_len,
                         char *langdir_out, size_t langdir_len)
{
    if (!text || !s) return false;
    Settings d;
    settings_defaults(&d);
    if (lang_out && lang_len) lang_out[0] = 0;
    if (langdir_out && langdir_len) langdir_out[0] = 0;
    bool any = false;
    char line[256];
    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = nl ? nl + 1 : p + strlen(p);
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' ')) line[--len] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *key = line, *val = eq + 1;
        if (!*val) continue;
        if (strcmp(key, "duration") == 0) {
            int v = atoi(val);
            if (v >= 1 && v <= 240) { d.duration_min = v; any = true; }
        } else if (strcmp(key, "bg") == 0) {
            if (parse_rgb(val, d.bg)) any = true;
        } else if (strcmp(key, "fg") == 0) {
            if (parse_rgb(val, d.fg)) any = true;
        } else if (strcmp(key, "transparent") == 0) {
            d.transparent_bg = (atoi(val) != 0); any = true;
        } else if (strcmp(key, "opacity") == 0) {
            int v = atoi(val);
            if (v >= 0 && v <= 100) { d.opacity = v; any = true; }
        } else if (strcmp(key, "action") == 0) {
            int v = atoi(val);
            if (v >= 0 && v <= 2) { d.end_action = (EndAction)v; any = true; }
        } else if (strcmp(key, "sound") == 0) {
            d.sound_on = (atoi(val) != 0); any = true;
        } else if (strcmp(key, "ext") == 0) {
            d.show_ext = (atoi(val) != 0); any = true;
        } else if (strcmp(key, "font") == 0) {
            int v = atoi(val);
            if (v >= 0 && v <= 2) { d.font_size = (FontSize)v; any = true; }
        } else if (strcmp(key, "tfont") == 0) {
            int v = atoi(val);
            if (v >= 0 && v <= 2) { d.timer_font_size = (FontSize)v; any = true; }
        } else if (strcmp(key, "save") == 0) {
            d.save_config = (atoi(val) != 0); any = true;
        } else if (strcmp(key, "lang") == 0 && lang_out && lang_len) {
            size_t k = 0;
            for (const char *q = val; *q && k + 1 < lang_len; q++) {
                if ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') ||
                    (*q >= '0' && *q <= '9') || *q == '_' || *q == '-')
                    lang_out[k++] = *q;
            }
            lang_out[k] = 0;
            any = true;
        } else if (strcmp(key, "langdir") == 0 && langdir_out && langdir_len) {
            size_t k = 0;
            for (const char *q = val; *q && k + 1 < langdir_len; q++) {
                if ((unsigned char)*q >= 0x20) langdir_out[k++] = *q;
            }
            langdir_out[k] = 0;
            any = true;
        }
    }
    if (any) *s = d;
    return any;
}
