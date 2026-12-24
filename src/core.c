#include "core.h"
#include <stdio.h>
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
    if (!sound_on) { beepseq_clear(b); return; }
    /* 到点响 3 声「叮～」，间隔 1 秒，替代原来的 3 组 × 3 声短促蜂鸣 */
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
    while (b->fired < PT_BEEP_COUNT) {
        int64_t offset = (int64_t)b->fired * PT_BEEP_INTERVAL_MS;
        if (elapsed < offset) break;
        if (g_ops.beep) g_ops.beep();
        b->fired++;
    }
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
             "tfont=%d\n",
             s->duration_min,
             s->bg[0], s->bg[1], s->bg[2],
             s->fg[0], s->fg[1], s->fg[2],
             s->transparent_bg ? 1 : 0,
             s->opacity,
             (int)s->end_action,
             s->sound_on ? 1 : 0,
             s->show_ext ? 1 : 0,
             (int)s->font_size,
             (int)s->timer_font_size);
}
