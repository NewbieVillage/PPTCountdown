#ifndef PPTCOUNTDOWN_CORE_H
#define PPTCOUNTDOWN_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    END_EXIT_SHOW = 0,
    END_BLINK = 1,
    END_NEGATIVE = 2
} EndAction;

typedef enum {
    ST_SETUP = 0,
    ST_READY = 1,
    ST_RUNNING = 2,
    ST_PAUSED = 3,
    ST_BLINK = 4,
    ST_NEGATIVE = 5,
    ST_STOPPED = 6
} TimerState;

typedef struct {
    int duration_min;
    unsigned char bg[3];
    unsigned char fg[3];
    bool transparent_bg;
    int opacity;
    EndAction end_action;
    bool sound_on;
} Settings;

typedef struct {
    Settings settings;
    TimerState state;
    bool paused;
    bool negative_mode;
    int64_t deadline_ms;
    int64_t paused_remaining_ms;
    int64_t zero_ms;
    int64_t last_display_ms;
} TimerCore;

typedef struct {
    int64_t start_ms;
    int fired;
} BeepSeq;

void settings_defaults(Settings *s);
void core_init(TimerCore *tc, const Settings *s);
void core_start(TimerCore *tc, const Settings *s);
void core_reset(TimerCore *tc);
bool core_tick(TimerCore *tc, bool slideshow_active, bool foreground);
int core_seconds(const TimerCore *tc);
void core_format(const TimerCore *tc, char *buf, size_t len);
int64_t core_now_ms(void);

void beepseq_start(BeepSeq *b, bool sound_on);
void beepseq_clear(BeepSeq *b);
void beepseq_poll(BeepSeq *b);

void platform_beep(void);
void platform_exit_slideshow(void);

#endif
