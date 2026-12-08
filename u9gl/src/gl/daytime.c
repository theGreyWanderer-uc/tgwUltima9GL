#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "daytime.h"
#include "../../addresses.h"
#include "../common/buildid.h"
#include "../fix/fixmem.h"

void u9log_line(const char *fmt, ...);

#define TICKS_PER_SEC   150u
#define TICKS_PER_DAY   12960000u

static int g_held = -1;
static int g_weatherHeld;
static int g_redoFor = -1;
static int g_redoFrames;

static uintptr_t clock_obj(void)
{
    uintptr_t c = readable4(U9_WORLDCLOCK_PTR) ? rd32(U9_WORLDCLOCK_PTR) : 0;
    return (c && readable4(c + U9_CLOCK_DAY)) ? c : 0;
}

int u9daytime_read(int *seconds, int *day)
{
    uintptr_t c = clock_obj();
    if (!c) return 0;
    if (seconds) *seconds = (int)((rd32(c + U9_CLOCK_TICKS) / TICKS_PER_SEC) % U9DAY_SECONDS);
    if (day) *day = (int)rd32(c + U9_CLOCK_DAY);
    return 1;
}

int u9daytime_set(int seconds)
{
    uintptr_t c = clock_obj();
    if (!c || seconds < 0 || seconds >= U9DAY_SECONDS || !u9build_is_exact()) return 0;
    *(volatile uint32_t *)(c + U9_CLOCK_TICKS) = (uint32_t)seconds * TICKS_PER_SEC;
    if (readable4(U9_SKY + U9_SKY_LAST_CLOCK))
        *(volatile uint32_t *)(U9_SKY + U9_SKY_LAST_CLOCK) = (uint32_t)seconds * TICKS_PER_SEC;
    if (g_held >= 0) g_held = seconds;
    g_redoFor = seconds;
    g_redoFrames = 120;
    u9log_line("DAYTIME set %02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    return 1;
}

int u9daytime_hold(int seconds)
{
    if (seconds < 0 || seconds >= U9DAY_SECONDS || !clock_obj()) return 0;
    g_held = seconds;
    u9log_line("DAYTIME held at %02d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60);
    return 1;
}

void u9daytime_free(void)
{
    if (g_held >= 0) u9log_line("DAYTIME free");
    g_held = -1;
}

int u9daytime_held(void) { return g_held; }

static void redo_sky(void)
{
    int d;
    if (g_redoFor < 0) return;
    if (--g_redoFrames < 0 || !readable4(U9_SKY + U9_SKY_REDO)) { g_redoFor = -1; return; }
    d = (int)rd32(U9_SKY + U9_SKY_TIME) - g_redoFor;
    if (d < 0) d += U9DAY_SECONDS;
    if (d >= 5) return;
    *(volatile uint32_t *)(U9_SKY + U9_SKY_REDO) = 1;
    g_redoFor = -1;
}

static void wr32(uintptr_t a, uint32_t v) { *(volatile uint32_t *)a = v; }

int u9weather_read(U9Weather *w)
{
    if (!readable4(U9_SKY + U9_SKY_FOG_DENSITY)) return 0;
    w->level    = (int)rd32(U9_SKY + U9_SKY_WEATHER_LEVEL);
    w->stormLeftS = (int)rd32(U9_SKY + U9_SKY_STORM_LEFT) / (int)TICKS_PER_SEC;
    w->storm    = *(volatile float *)(U9_SKY + U9_SKY_STORM);
    w->strength = *(volatile float *)(U9_SKY + U9_SKY_STORM_STRENGTH);
    w->fogScale = *(volatile float *)(U9_SKY + U9_SKY_FOG_SCALE);
    w->fogDensity = *(volatile float *)(U9_SKY + U9_SKY_FOG_DENSITY);
    return 1;
}

static int calm_write(void)
{
    static const struct { uint32_t off, val; } calm[] = {
        { U9_SKY_STORM_LEFT, 0 }, { U9_SKY_STORM_RATE, 0 }, { U9_SKY_FOG_RATE, 0 },
        { U9_SKY_STORM_STRENGTH, 0 }, { U9_SKY_STORM, 0 }, { U9_SKY_FOG_SCALE, 0x3F800000u },
    };
    unsigned i;
    int changed = 0;
    if (!readable4(U9_SKY + U9_SKY_REDO) || !u9build_is_exact()) return 0;
    for (i = 0; i < sizeof calm / sizeof calm[0]; i++)
        if (rd32(U9_SKY + calm[i].off) != calm[i].val) { wr32(U9_SKY + calm[i].off, calm[i].val); changed = 1; }
    if (changed) wr32(U9_SKY + U9_SKY_REDO, 1);
    return changed;
}

int u9weather_calm(void)
{
    if (!readable4(U9_SKY + U9_SKY_REDO) || !u9build_is_exact()) return 0;
    calm_write();
    wr32(U9_SKY + U9_SKY_REDO, 1);
    u9log_line("WEATHER calm");
    return 1;
}

void u9weather_hold(int on)
{
    if (on && !g_weatherHeld) u9log_line("WEATHER held calm");
    if (!on && g_weatherHeld) u9log_line("WEATHER free");
    g_weatherHeld = on;
}

int u9weather_held(void) { return g_weatherHeld; }

void u9daytime_frame(void)
{
    uintptr_t c;
    uint32_t want;
    redo_sky();
    if (g_weatherHeld && readable4(U9_SKY + U9_SKY_REDO)) {
        float st = *(volatile float *)(U9_SKY + U9_SKY_STORM_STRENGTH);
        float fs = *(volatile float *)(U9_SKY + U9_SKY_FOG_SCALE);
        int left = (int)rd32(U9_SKY + U9_SKY_STORM_LEFT);
        if (calm_write())
            u9log_line("WEATHER calm again: strength %.3f, fog scale %.3f, storm ticks %d before",
                       st, fs, left);
    }
    if (g_held < 0 || !(c = clock_obj())) return;
    want = (uint32_t)g_held * TICKS_PER_SEC;
    if (rd32(c + U9_CLOCK_TICKS) != want)
        *(volatile uint32_t *)(c + U9_CLOCK_TICKS) = want;
    if (readable4(U9_SKY + U9_SKY_LAST_CLOCK)) wr32(U9_SKY + U9_SKY_LAST_CLOCK, want);
}

static int parse_time(const char *s, int now)
{
    int h = 0, m = 0, sec = 0, n;
    char tail;
    if (*s == '+' || *s == '-') {
        long mins = strtol(s, NULL, 10);
        long t = (long)now + mins * 60L;
        t %= U9DAY_SECONDS;
        if (t < 0) t += U9DAY_SECONDS;
        return (int)t;
    }
    n = sscanf(s, "%d:%d:%d%c", &h, &m, &sec, &tail);
    if (n < 1 || n > 3 || h < 0 || h > 23 || m < 0 || m > 59 || sec < 0 || sec > 59) return -1;
    return h * 3600 + m * 60 + sec;
}

void u9weather_command(const char *arg, void (*out)(const char *fmt, ...))
{
    static const char *const lvl[] = { "clear", "light", "cloudy", "rain", "storm" };
    U9Weather w;
    while (arg && *arg == ' ') arg++;
    if (arg && !strcmp(arg, "calm")) {
        out(u9weather_calm() ? "weather calm: no storm, fog scale 1 (as the game starts)" : "no sky yet");
        return;
    }
    if (arg && *arg) { out("usage: weather [calm]"); return; }
    if (!u9weather_read(&w)) { out("no sky yet"); return; }
    out("%s (level %d): storm %.2f, strength %.2f, %d s of storm left, fog scale %.2f, fog density %.2g%s",
        w.level >= 0 && w.level <= 4 ? lvl[w.level] : "?", w.level, w.storm, w.strength, w.stormLeftS,
        w.fogScale, w.fogDensity, g_weatherHeld ? " - held calm by the bench" : "");
    out("weather calm - no storm and the thinnest fog, as the game starts");
}

void u9daytime_command(const char *arg, void (*out)(const char *fmt, ...))
{
    char buf[64], *w, *rest;
    int now, day, t;
    snprintf(buf, sizeof buf, "%s", arg ? arg : "");
    w = buf;
    rest = w;
    while (*rest && *rest != ' ') rest++;
    if (*rest) *rest++ = 0;
    while (*rest == ' ') rest++;
    if (!u9daytime_read(&now, &day)) { out("no world clock yet"); return; }

    if (!*w) {
        out("%02d:%02d:%02d, day %d%s", now / 3600, now / 60 % 60, now % 60, day,
            g_held >= 0 ? " - held (time free lets it run)" : "");
        out("time <hh[:mm[:ss]]> | time +/-<minutes> | time hold [<time>] | time free");
        return;
    }
    if (!strcmp(w, "free")) {
        u9daytime_free();
        out("time runs again from %02d:%02d", now / 3600, now / 60 % 60);
        return;
    }
    if (!strcmp(w, "hold")) {
        t = *rest ? parse_time(rest, now) : now;
        if (t < 0) { out("usage: time hold [<hh[:mm[:ss]]>]"); return; }
        if (t != now && !u9daytime_set(t)) { out("the time could not be set"); return; }
        u9daytime_hold(t);
        out("time held at %02d:%02d:%02d (time free lets it run)", t / 3600, t / 60 % 60, t % 60);
        return;
    }
    t = parse_time(w, now);
    if (t < 0) { out("usage: time <hh[:mm[:ss]]> | time +/-<minutes> | time hold [<time>] | time free"); return; }
    if (!u9daytime_set(t)) { out("the time could not be set (no world clock)"); return; }
    out("time set to %02d:%02d:%02d, same day%s", t / 3600, t / 60 % 60, t % 60, g_held >= 0 ? ", still held" : "");
}
