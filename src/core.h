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
    FONT_SMALL = 0,
    FONT_MEDIUM = 1,
    FONT_LARGE = 2
} FontSize;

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
    bool show_ext;
    FontSize font_size;
    FontSize timer_font_size;
    bool save_config;
} Settings;

typedef struct {
    int64_t start_ms;
    int fired;
} BeepSeq;

/* 悬浮窗绘制/状态签名：两端统一比较，避免各自漏字段 */
typedef struct {
    char text[32];
    int opacity;
    bool transparent;
    bool blink_active;
    bool show;
    unsigned char fg[3];
    unsigned char bg[3];
} CoreDisplaySig;

typedef struct {
    Settings settings;
    TimerState state;
    bool paused;
    bool negative_mode;
    int64_t deadline_ms;
    int64_t paused_remaining_ms;
    int64_t zero_ms;
    int64_t last_display_ms;
    BeepSeq beepseq;
    bool saw_presenter;
    bool last_show;
    bool sig_valid;
    CoreDisplaySig last_sig;
} TimerCore;

/* 平台适配器：所有必须调用系统 API 的能力以函数指针注入，核心逻辑保持平台无关 */
typedef struct {
    int64_t (*now_ms)(void);
    bool (*foreground)(void);        /* 演示软件是否前台 */
    bool (*slideshow_active)(void);  /* 放映状态（含前台判定） */
    bool (*presenter_exists)(void);  /* 演示进程是否仍在 */
    void (*beep)(void);
    void (*exit_slideshow)(void);
    void (*temp_write)(const Settings *s);
    void (*temp_remove)(void);
    /* 可选：平台自行播放整段到点提示音（如独立线程同步播放，避免被跨进程调用阻塞或打断） */
    void (*beep_seq)(int count, int interval_ms);
} CorePlatform;

void core_set_platform(const CorePlatform *ops);
const CorePlatform *core_platform(void);

void settings_defaults(Settings *s);
void core_init(TimerCore *tc, const Settings *s);
void core_start(TimerCore *tc, const Settings *s);
void core_reset(TimerCore *tc);
bool core_tick(TimerCore *tc, bool slideshow_active, bool foreground);
int core_seconds(const TimerCore *tc);
void core_format(const TimerCore *tc, char *buf, size_t len);

void beepseq_start(BeepSeq *b, bool sound_on);
void beepseq_clear(BeepSeq *b);
void beepseq_poll(BeepSeq *b);

/* 每 100 ms 调用一次：统一处理放映判定、状态机、提示音、闪烁相位与显示签名。
 * 返回是否发生了显隐变化；sig 为本次应显示的签名，changed 表示签名相比上次有变化。 */
bool core_poll(TimerCore *tc, CoreDisplaySig *sig, bool *changed);
bool core_sig_first(const TimerCore *tc);

/* key=value 格式的设置序列化与解析（临时文件 / 可选配置文件共用） */
void core_serialize_settings(const Settings *s, char *buf, size_t len);
bool core_parse_settings(const char *text, Settings *s,
                         char *lang_out, size_t lang_len,
                         char *langdir_out, size_t langdir_len);

#endif
