#include <windows.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../common/patchmgr.h"
#include "../common/symbols.h"
#include "../injection/config.h"
#include "../common/u9time.h"
#include "fixmem.h"
#include "soundcheck.h"

void u9log_line(const char *fmt, ...);

#define SOUND_ENTRIES   0x78u
#define ENT_NEXT        0x04u
#define ENT_HANDLE      0x08u
#define ENT_TYPE        0x0Cu
#define ENT_SET         0x10u
#define ENT_ONESHOT     0x14u
#define ENT_SOUND       0x28u
#define SET_LIST_VT     0x08u
#define SET_LIST_VTABLE 0x00741B4Cu

#define RET_PLAYONCE_OLD   0x00538033u
#define RET_UPDATE_STOPPED 0x00536240u
#define RET_ENTRY_DTOR_SET 0x00535AAAu
#define RET_ENTRY_DTOR_ONE 0x00535AC1u

#define WALK_MAX   1024u
#define LINE_CAP   400u
#define DEAD_SLOTS 131072u
#define DEAD_LIMIT 98000u

static int       g_mode;
static DWORD     g_t0;
static uintptr_t g_sound;
static unsigned  g_lines;
static unsigned  g_inits, g_clears, g_clearsExpected, g_clearsHeld, g_clearsInList;
static unsigned  g_doubleClears, g_staleAtPlay, g_staleAtUpdate, g_staleSet, g_repaired;
static unsigned  g_deadResets, g_walkCut, g_updates, g_plays, g_listEmptied;

static void slog(const char *fmt, ...)
{
    char line[480];
    va_list ap;

    if (g_lines >= LINE_CAP) {
        if (g_lines == LINE_CAP) {
            g_lines++;
            u9log_line("SNDCHK line cap reached - counting continues");
        }
        return;
    }
    g_lines++;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    u9log_line("SNDCHK %7lu ms %s", (unsigned long)(u9time_now() - g_t0), line);
}

typedef struct { uintptr_t set, by; DWORD at; } Dead;
static Dead     g_dead[DEAD_SLOTS];
static unsigned g_deadCount;

static unsigned dead_home(uintptr_t p) { return (unsigned)((p >> 2) * 2654435761u) & (DEAD_SLOTS - 1u); }

static Dead *dead_find(uintptr_t p)
{
    unsigned i = dead_home(p), n;
    for (n = 0; n < DEAD_SLOTS; n++, i = (i + 1u) & (DEAD_SLOTS - 1u)) {
        if (!g_dead[i].set) return 0;
        if (g_dead[i].set == p) return &g_dead[i];
    }
    return 0;
}

static void dead_add(uintptr_t p, uintptr_t by)
{
    Dead *d = dead_find(p);
    unsigned i;

    if (d) { d->by = by; d->at = u9time_now(); return; }
    if (g_deadCount >= DEAD_LIMIT) {
        memset(g_dead, 0, sizeof g_dead);
        g_deadCount = 0;
        g_deadResets++;
    }
    for (i = dead_home(p); g_dead[i].set; i = (i + 1u) & (DEAD_SLOTS - 1u)) {}
    g_dead[i].set = p;
    g_dead[i].by = by;
    g_dead[i].at = u9time_now();
    g_deadCount++;
}

static void dead_remove(uintptr_t p)
{
    Dead *d = dead_find(p);
    unsigned i, j;

    if (!d) return;
    i = (unsigned)(d - g_dead);
    j = i;
    for (;;) {
        unsigned h;
        g_dead[i].set = 0;
        for (;;) {
            j = (j + 1u) & (DEAD_SLOTS - 1u);
            if (!g_dead[j].set) { g_deadCount--; return; }
            h = dead_home(g_dead[j].set);
            if (i <= j ? (h <= i || h > j) : (h <= i && h > j)) break;
        }
        g_dead[i] = g_dead[j];
        i = j;
    }
}

static uint32_t rd32s(uintptr_t p) { return readable4(p) ? rd32(p) : 0u; }

static uintptr_t obj_of(uint32_t h)
{
    uintptr_t tab = rd32s(ENTITY_TABLE);
    if (!h || !tab) return 0;
    return rd32s(tab + h * 12u + 8u);
}

static void entry_text(uintptr_t e, char *out, size_t n)
{
    uint32_t h = rd32s(e + ENT_HANDLE);
    snprintf(out, n, "entry %08X (handle %u, obj %08X, type %u, sound %08X)",
             (unsigned)e, (unsigned)h, (unsigned)obj_of(h),
             (unsigned)(rd32s(e + ENT_TYPE) & 0xFFFFu), (unsigned)rd32s(e + ENT_SOUND));
}

typedef void (*EntryFn)(uintptr_t entry, void *ctx);

static void walk_entries(uintptr_t sound, EntryFn fn, void *ctx)
{
    uintptr_t e;
    unsigned n = 0;

    if (!sound || !readable4(sound + SOUND_ENTRIES)) return;
    for (e = rd32(sound + SOUND_ENTRIES); e; e = rd32(e + ENT_NEXT)) {
        if (!readable4(e + ENT_SOUND) || ++n > WALK_MAX) { g_walkCut++; return; }
        fn(e, ctx);
    }
}

typedef struct { uintptr_t set, by; } ClearCtx;

static void on_clear_entry(uintptr_t e, void *vctx)
{
    const ClearCtx *c = (const ClearCtx *)vctx;
    unsigned field;
    char who[160];

    if (rd32(e + ENT_ONESHOT) == c->set) field = ENT_ONESHOT;
    else if (rd32(e + ENT_SET) == c->set) field = ENT_SET;
    else return;

    if (field == ENT_ONESHOT && (c->by == RET_PLAYONCE_OLD || c->by == RET_UPDATE_STOPPED)) {
        g_clearsExpected++;
        return;
    }
    if ((c->by == RET_ENTRY_DTOR_SET || c->by == RET_ENTRY_DTOR_ONE) &&
        e == rd32s(g_sound + SOUND_ENTRIES)) {
        g_listEmptied++;
        return;
    }
    entry_text(e, who, sizeof who);
    if (c->by == RET_ENTRY_DTOR_SET || c->by == RET_ENTRY_DTOR_ONE) {
        g_clearsInList++;
        slog("an entry is being destroyed while still in the list: set %08X at +%02X of %s",
             (unsigned)c->set, field, who);
        return;
    }
    g_clearsHeld++;
    slog("set %08X cleared from %08X while %s holds it at +%02X%s", (unsigned)c->set,
         (unsigned)c->by, who, field,
         (g_mode >= 2 && field == ENT_ONESHOT) ? " - pointer cleared" : "");
    if (g_mode >= 2 && field == ENT_ONESHOT) {
        *(volatile uint32_t *)(e + ENT_ONESHOT) = 0;
        g_repaired++;
    }
}

typedef struct { const char *where; unsigned *count; } StaleCtx;

static void on_stale_entry(uintptr_t e, void *vctx)
{
    const StaleCtx *c = (const StaleCtx *)vctx;
    unsigned k;
    static const unsigned fields[2] = { ENT_ONESHOT, ENT_SET };

    for (k = 0; k < 2; k++) {
        uintptr_t set = rd32(e + fields[k]);
        const Dead *d;
        char who[160];
        int fix;

        if (!set || !(d = dead_find(set))) continue;
        fix = g_mode >= 2 && fields[k] == ENT_ONESHOT;
        (*c->count)++;
        if (fields[k] == ENT_SET) g_staleSet++;
        entry_text(e, who, sizeof who);
        slog("at %s: %s holds freed set %08X at +%02X, cleared from %08X %lu ms ago;"
             " its list vtable now %08X%s", c->where, who, (unsigned)set, fields[k],
             (unsigned)d->by, (unsigned long)(u9time_now() - d->at),
             (unsigned)rd32s(set + SET_LIST_VT),
             fix ? " - pointer cleared" : fields[k] == ENT_SET ? " - left (the update needs +0x10)" : "");
        if (fix) {
            *(volatile uint32_t *)(e + ENT_ONESHOT) = 0;
            g_repaired++;
        }
    }
}

typedef void *(U9CALL *InitFn)(void *self);
typedef void  (U9CALL *ClearFn)(void *self);
typedef void  (U9CALL *UpdateFn)(void *self);
typedef int   (U9CALL *PlayOnceFn)(void *self, uint32_t a, uint32_t b, uint32_t c, uint32_t d);
static InitFn     o_init;
static ClearFn    o_clear;
static UpdateFn   o_update;
static PlayOnceFn o_playOnce;

static void *U9CALL h_init(void *self)
{
    g_inits++;
    dead_remove((uintptr_t)self);
    return o_init(self);
}

static void U9CALL h_clear(void *self)
{
    uintptr_t by = (uintptr_t)__builtin_return_address(0);
    uintptr_t set = (uintptr_t)self;
    const Dead *d = dead_find(set);

    g_clears++;
    if (d) {
        g_doubleClears++;
        slog("set %08X cleared twice: now from %08X, before from %08X %lu ms ago",
             (unsigned)set, (unsigned)by, (unsigned)d->by,
             (unsigned long)(u9time_now() - d->at));
    }
    if (!g_sound) g_sound = rd32s(0x00AD1324u);
    {
        ClearCtx c = { set, by };
        walk_entries(g_sound, on_clear_entry, &c);
    }
    dead_add(set, by);
    o_clear(self);
}

static void U9CALL h_update(void *self)
{
    StaleCtx c = { "update", &g_staleAtUpdate };
    g_sound = (uintptr_t)self;
    g_updates++;
    walk_entries(g_sound, on_stale_entry, &c);
    o_update(self);
}

static int U9CALL h_play_once(void *self, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    StaleCtx s = { "play", &g_staleAtPlay };
    g_sound = (uintptr_t)self;
    g_plays++;
    walk_entries(g_sound, on_stale_entry, &s);
    return o_playOnce(self, a, b, c, d);
}

void u9sndchk_install(void)
{
    static const uint8_t expInit[11]  = { 0x8B, 0xC1, 0x33, 0xC9, 0xC7, 0x40, 0x08, 0x4C, 0x1B, 0x74, 0x00 };
    static const uint8_t expClear[7]  = { 0x6A, 0xFF, 0x68, 0x7B, 0xFB, 0x72, 0x00 };
    static const uint8_t expUpdate[5] = { 0x83, 0xEC, 0x44, 0x53, 0x55 };
    static const uint8_t expPlay[7]   = { 0x6A, 0xFF, 0x68, 0xC3, 0xFE, 0x72, 0x00 };
    static const U9PatchSpec specInit = {
        "SNDCHK_SET_INIT", U9PATCH_INLINE, U9SYM_SNDSET_INIT, 11, expInit, 11, U9PF_EXCLUSIVE };
    static const U9PatchSpec specClear = {
        "SNDCHK_SET_CLEAR", U9PATCH_INLINE, U9SYM_SNDSET_CLEAR, 7, expClear, 7, U9PF_EXCLUSIVE };
    static const U9PatchSpec specUpdate = {
        "SNDCHK_UPDATE_OBJECTS", U9PATCH_INLINE, U9SYM_SOUND_UPDATE_OBJECTS, 5, expUpdate, 5,
        U9PF_EXCLUSIVE };
    static const U9PatchSpec specPlay = {
        "SNDCHK_PLAY_ONCE", U9PATCH_INLINE, U9SYM_SOUND_PLAY_ONCE, 7, expPlay, 7, U9PF_EXCLUSIVE };

    g_mode = u9cfg_int("diag_sound_check", 0);
    if (g_mode <= 0) return;
    g_t0 = u9time_now();

    o_init = (InitFn)u9patch_install(&specInit, (void *)h_init);
    o_clear = o_init ? (ClearFn)u9patch_install(&specClear, (void *)h_clear) : 0;
    o_update = (UpdateFn)u9patch_install(&specUpdate, (void *)h_update);
    o_playOnce = (PlayOnceFn)u9patch_install(&specPlay, (void *)h_play_once);
    u9log_line("SNDCHK sound data check (F-29/F-30) %s: set init %s, set clear %s, update %s,"
               " play once %s; %s", g_mode >= 2 ? "on, clearing dead one-shot pointers" : "on, watch only",
               o_init ? "hooked" : "REFUSED", o_clear ? "hooked" : "REFUSED",
               o_update ? "hooked" : "REFUSED", o_playOnce ? "hooked" : "REFUSED",
               (o_init && o_clear) ? "freed sets are remembered until handed out again"
                                   : "without both set hooks nothing is checked");
}

void u9sndchk_report(void)
{
    if (g_mode <= 0) return;
    u9log_line("SNDCHK totals: %u sets made, %u cleared (%u by the two callers that drop the pointer"
               " next, %u as the whole list was emptied); %u cleared while an entry still held them,"
               " %u entries destroyed while still listed otherwise, %u cleared twice", g_inits, g_clears,
               g_clearsExpected, g_listEmptied,
               g_clearsHeld, g_clearsInList, g_doubleClears);
    u9log_line("SNDCHK totals: freed sets found in entries %u at a play (of %u), %u at an update"
               " (of %u), %u of them an entry's own set; %u pointers cleared; %u freed sets"
               " remembered, table started over %u times; %u walks cut short", g_staleAtPlay,
               g_plays, g_staleAtUpdate, g_updates, g_staleSet, g_repaired, g_deadCount,
               g_deadResets, g_walkCut);
}
