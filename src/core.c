#include "core.h"
#include <stdio.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <mach/mach_time.h>
#endif

static int64_t monotonic_ms(void)
{
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static bool initialized = false;
    if (!initialized) {
        QueryPerformanceFrequency(&freq);
        initialized = true;
    }
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return (int64_t)(counter.QuadPart * 1000 / freq.QuadPart);
#else
    static mach_timebase_info_data_t timebase;
    static bool initialized = false;
    if (!initialized) {
        mach_timebase_info(&timebase);
        initialized = true;
    }
    uint64_t t = mach_absolute_time();
    return (int64_t)(t * timebase.numer / timebase.denom / 1000000ULL);
#endif
}

int64_t core_now_ms(void)
{
    return monotonic_ms();
}

void settings_defaults(Settings *s)
{
    s->duration_min = 5;
    s->bg[0] = 0; s->bg[1] = 0; s->bg[2] = 0;
    s->fg[0] = 0; s->fg[1] = 255; s->fg[2] = 0;
    s->transparent_bg = true;
    s->opacity = 100;
    s->end_action = END_NEGATIVE;
    s->sound_on = true;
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
}

void core_reset(TimerCore *tc)
{
    tc->state = ST_READY;
    tc->paused = false;
    tc->negative_mode = false;
    tc->deadline_ms = 0;
    tc->paused_remaining_ms = 0;
    tc->zero_ms = 0;
}

static void core_reach_zero(TimerCore *tc, int64_t now)
{
    tc->zero_ms = now;
    if (tc->settings.end_action == END_EXIT_SHOW) {
        platform_exit_slideshow();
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
            /* 离开前台或退出放映都暂停，保留剩余时间 */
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
            /* 保留负数阶段已消耗的时间 */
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

void beepseq_start(BeepSeq *b, bool sound_on)
{
    if (!sound_on) { beepseq_clear(b); return; }
    b->start_ms = core_now_ms();
    b->fired = 0;
}

void beepseq_clear(BeepSeq *b)
{
    b->start_ms = 0;
    b->fired = 9;
}

void beepseq_poll(BeepSeq *b)
{
    if (b->fired >= 9) return;
    int64_t elapsed = core_now_ms() - b->start_ms;
    while (b->fired < 9) {
        int group = b->fired / 3;
        int within = b->fired % 3;
        int64_t offset = (int64_t)group * 1000 + (int64_t)within * 200;
        if (elapsed < offset) break;
        platform_beep();
        b->fired++;
    }
}
