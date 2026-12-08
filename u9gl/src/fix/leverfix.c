#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "../common/patchmgr.h"
#include "../common/symbols.h"
#include "../injection/config.h"
#include "fixmem.h"
#include "leverfix.h"

void u9log_line(const char *fmt, ...);

#define PROC_HANDLE        0xD8u
#define PROC_TRIGGERS      0xE0u
#define PROC_CUR           0x170u
#define PROC_TARGET        0x174u
#define LEVER_ON_BIT       0x4000u
#define PROC_TYPE_LEVER    0x0E
#define FRAME_DELTA        0x0083D3A0u
#define FIND_ITEM_PROCESS  0x00576FD0u
#define OBJECT_WORLD_POSITION 0x004BE730u
#define MAX_LINES          3000u
#define MAX_PROCS          32

typedef void  (U9CALL *StepFn)(void *self);
typedef void  (U9CALL *UseFn)(void *usecode);
typedef void *(U9CALL *WorldPosFn)(uintptr_t obj, void *out);
typedef void *(__attribute__((fastcall)) *FindProcFn)(uintptr_t obj, int type);

static StepFn   o_step;
static UseFn    o_use;
void           *g_leverFtol;
int32_t         g_leverResult[2];
static int      g_fix, g_watch, g_sites;
static unsigned g_testMs;
static unsigned g_reads, g_rounded, g_stepsFixed, g_lifted;
static unsigned g_lines, g_uses, g_usesBusy, g_steps, g_stuck, g_lost, g_zero, g_done;

static struct { int on; double read, step; int readInt, stepInt, haveStep; } g_cur;

static struct { uintptr_t proc; unsigned steps; } g_procs[MAX_PROCS];

static int trunc_int(double x) { return (int)x; }
static int round_int(double x) { return (int)(x >= 0.0 ? x + 0.5 : x - 0.5); }

int __attribute__((cdecl, used)) u9lever_note(double x, int site)
{
    int r = trunc_int(x);
    if (g_fix) {
        if (site == 0) {
            g_reads++;
            r = round_int(x);
            if (r != trunc_int(x)) g_rounded++;
        } else {
            g_stepsFixed++;
            r = round_int(x);
            if (r == 0 && x != 0.0) { r = x > 0.0 ? 1 : -1; g_lifted++; }
        }
    }
    if (g_cur.on) {
        if (site == 0) { g_cur.read = x; g_cur.readInt = r; }
        else { g_cur.step = x; g_cur.stepInt = r; g_cur.haveStep = 1; }
    }
    if (!g_fix) return 0;
    g_leverResult[0] = r;
    g_leverResult[1] = r < 0 ? -1 : 0;
    return 1;
}

void lever_stub_read(void);
void lever_stub_down(void);
void lever_stub_up(void);
__asm__(
    ".text\n"
    ".globl _lever_stub_read\n"
    "_lever_stub_read:\n"
    "    pushl $0\n"
    "    jmp  lever_stub_common\n"
    ".globl _lever_stub_down\n"
    "_lever_stub_down:\n"
    "    pushl $1\n"
    "    jmp  lever_stub_common\n"
    ".globl _lever_stub_up\n"
    "_lever_stub_up:\n"
    "    pushl $2\n"
    "lever_stub_common:\n"
    "    fld  %st(0)\n"
    "    sub  $8, %esp\n"
    "    fstpl (%esp)\n"
    "    call _u9lever_note\n"
    "    add  $12, %esp\n"
    "    test %eax, %eax\n"
    "    jz   1f\n"
    "    fstp %st(0)\n"
    "    movl _g_leverResult, %eax\n"
    "    movl _g_leverResult+4, %edx\n"
    "    ret\n"
    "1:  jmp  *_g_leverFtol\n");

static unsigned proc_steps(uintptr_t proc)
{
    int i, free_ = -1;
    for (i = 0; i < MAX_PROCS; i++) {
        if (g_procs[i].proc == proc) return ++g_procs[i].steps;
        if (!g_procs[i].proc && free_ < 0) free_ = i;
    }
    if (free_ < 0) free_ = (int)(proc % MAX_PROCS);
    g_procs[free_].proc = proc;
    g_procs[free_].steps = 1;
    return 1;
}

static void proc_forget(uintptr_t proc)
{
    int i;
    for (i = 0; i < MAX_PROCS; i++) if (g_procs[i].proc == proc) g_procs[i].proc = 0;
}

static uintptr_t lever_object(uint32_t handle)
{
    uintptr_t tbl, slot;
    if (!readable4(ENTITY_TABLE)) return 0;
    tbl = rd32(ENTITY_TABLE);
    if (!tbl) return 0;
    slot = tbl + (uintptr_t)handle * 0x0Cu + 8;
    if (!readable4(slot)) return 0;
    slot = rd32(slot);
    return (slot && readable4(slot + 0x14)) ? slot : 0;
}

static void U9CALL h_step(void *self)
{
    uintptr_t proc = (uintptr_t)self;
    uint32_t  handle = rd32(proc + PROC_HANDLE);
    uintptr_t obj = lever_object(handle);
    int       before = (int)rd32(proc + PROC_CUR), target = (int)rd32(proc + PROC_TARGET);
    unsigned  trig = rd32(proc + PROC_TRIGGERS);
    unsigned  real = readable4(FRAME_DELTA) ? rd32(FRAME_DELTA) : 0;
    unsigned  ms = g_testMs ? g_testMs : real;
    int       read, step = 0, now;
    unsigned  n;

    memset(&g_cur, 0, sizeof g_cur);
    g_cur.on = 1;
    g_cur.read = -1.0;
    if (g_testMs) *(volatile uint32_t *)FRAME_DELTA = g_testMs;
    o_step(self);
    if (g_testMs) *(volatile uint32_t *)FRAME_DELTA = real;
    g_cur.on = 0;
    if (g_cur.read < 0.0) return;

    g_steps++;
    read = g_cur.readInt;
    now = read;
    if (g_cur.haveStep) {
        step = g_cur.stepInt;
        now = read - step;
        if (read > target && now < target) now = target;
        if (read < target && now > target) now = target;
    }
    if (g_cur.read - trunc_int(g_cur.read) >= 0.5) g_lost++;
    if (g_cur.haveStep && step == 0) g_zero++;
    n = proc_steps(proc);
    if (now == target) g_done++;
    else if (n > 1 && now == before) g_stuck++;

    if (g_lines < MAX_LINES && (n <= 3 || now == target || n % 30 == 0)) {
        struct { int32_t x, y; int16_t z, pad; } pos = { 0, 0, 0, 0 };
        char was[24] = "new drive";
        if (n > 1) wsprintfA(was, "was %d", before);
        if (obj) ((WorldPosFn)OBJECT_WORLD_POSITION)(obj, &pos);
        g_lines++;
        u9log_line("LEVER step proc %08X #%u handle %u type %u at %d,%d,%d | %s, read %.4f -> %d,"
                   " target %d, frame %u ms%s, step %s%.3f -> %d, now %d%s%s",
                   (unsigned)proc, n, (unsigned)handle, obj ? (unsigned)*(const uint16_t *)(obj + 0x0A) : 0u,
                   (int)pos.x, (int)pos.y, (int)pos.z, was, g_cur.read, read, target, ms,
                   g_testMs ? " (test)" : "",
                   g_cur.haveStep ? "" : "none ", g_cur.haveStep ? g_cur.step : 0.0, step, now,
                   now == target ? ((trig & 4) ? " DONE, triggers run" : " DONE") :
                   n > 1 && now == before ? " STUCK" : "",
                   n % 30 == 0 && now != target ? " (every 30th step shown)" : "");
    }
    if (now == target) proc_forget(proc);
}

static void U9CALL h_use(void *uc)
{
    uint32_t  handle = rd32((uintptr_t)uc);
    unsigned  mode = rd32((uintptr_t)uc + 0x0C);
    uintptr_t obj = lever_object(handle);
    int       busy = obj && ((FindProcFn)FIND_ITEM_PROCESS)(obj, PROC_TYPE_LEVER) != 0;

    g_uses++;
    if (busy) g_usesBusy++;
    if (obj && g_lines < MAX_LINES) {
        struct { int32_t x, y; int16_t z, pad; } pos = { 0, 0, 0, 0 };
        unsigned flags = rd32(obj + 0x14);
        ((WorldPosFn)OBJECT_WORLD_POSITION)(obj, &pos);
        g_lines++;
        u9log_line("LEVER use handle %u type %u at %d,%d,%d flags %08X %s mode %u%s",
                   (unsigned)handle, (unsigned)*(const uint16_t *)(obj + 0x0A),
                   (int)pos.x, (int)pos.y, (int)pos.z, flags,
                   (flags & LEVER_ON_BIT) ? "on (60)" : "off (0)", mode & 3u,
                   busy ? " - a lever process is already running for it" : "");
    }
    o_use(uc);
}

void u9lever_install(void)
{
    static const uint8_t expSlot[4] = { 0x40, 0x29, 0x63, 0x00 };
    static const uint8_t expUse[7]  = { 0x6A, 0xFF, 0x68, 0x5A, 0x5D, 0x73, 0x00 };
    static const uint8_t expRead[5] = { 0xE8, 0x5E, 0xE4, 0x0D, 0x00 };
    static const uint8_t expDown[5] = { 0xE8, 0x2C, 0xE4, 0x0D, 0x00 };
    static const uint8_t expUp[5]   = { 0xE8, 0xED, 0xE3, 0x0D, 0x00 };
    static const U9PatchSpec specSlot = {
        "LEVER_STEP", U9PATCH_VTABLE, U9SYM_LEVER_STEP_SLOT, 4, expSlot, 4, U9PF_EXCLUSIVE
    };
    static const U9PatchSpec specUse = {
        "LEVER_USE", U9PATCH_INLINE, U9SYM_LEVER_USE, 7, expUse, 7, U9PF_EXCLUSIVE
    };
    static const U9PatchSpec specRead = {
        "LEVER_READBACK", U9PATCH_CALLSITE, U9SYM_LEVER_READBACK_CALL, 5, expRead, 5, U9PF_EXCLUSIVE
    };
    static const U9PatchSpec specDown = {
        "LEVER_STEP_DOWN", U9PATCH_CALLSITE, U9SYM_LEVER_STEP_DOWN_CALL, 5, expDown, 5, U9PF_EXCLUSIVE
    };
    static const U9PatchSpec specUp = {
        "LEVER_STEP_UP", U9PATCH_CALLSITE, U9SYM_LEVER_STEP_UP_CALL, 5, expUp, 5, U9PF_EXCLUSIVE
    };
    void *r, *d = 0, *u = 0;
    int   fix = u9cfg_int("fix_lever_step", 1);

    g_watch = u9cfg_int("diag_lever_watch", 0);
    if (!fix && !g_watch) {
        u9log_line("Lever fix disabled by config - levers keep the engine's truncating drive");
        return;
    }
    r = u9patch_install(&specRead, (void *)lever_stub_read);
    if (r) {
        g_leverFtol = r;
        d = u9patch_install(&specDown, (void *)lever_stub_down);
        u = u9patch_install(&specUp, (void *)lever_stub_up);
    }
    g_sites = (r != 0) + (d != 0) + (u != 0);
    g_fix = fix && g_sites == 3;
    if (fix)
        u9log_line(g_fix ? "Lever fix on: the drive's angle read-back is rounded, every step moves at"
                           " least one degree (fix_lever_step)"
                         : "Lever fix INCOMPLETE: %d of 3 call sites hooked - levers behave as stock",
                   g_sites);
    if (!g_watch) return;
    g_testMs = (unsigned)u9cfg_int("diag_lever_frame_ms", 0);
    o_step = (StepFn)u9patch_install(&specSlot, (void *)h_step);
    o_use  = (UseFn)u9patch_install(&specUse, (void *)h_use);
    u9log_line("LEVER watch: step %s, use %s, %d of 3 conversions watched; a line per use, the first"
               " 3 steps of each drive, every 30th after, and the last",
               o_step ? "hooked" : "REFUSED", o_use ? "hooked" : "REFUSED", g_sites);
    if (g_testMs && o_step)
        u9log_line("LEVER watch: TEST - lever steps see a %u ms frame (diag_lever_frame_ms), the rest of"
                   " the game its real one", g_testMs);
}

void u9lever_report(void)
{
    if (g_fix)
        u9log_line("Lever fix: %u angle read-backs (%u rounded where truncation lost a degree), %u steps"
                   " (%u lifted from 0 to one degree)", g_reads, g_rounded, g_stepsFixed, g_lifted);
    if (o_step || o_use)
        u9log_line("LEVER totals: %u uses (%u while a drive was running), %u steps: %u reached the target,"
                   " %u STUCK, %u read-backs a truncation would lose half a degree or more on, %u steps"
                   " of 0, %u lines", g_uses, g_usesBusy, g_steps, g_done, g_stuck, g_lost, g_zero, g_lines);
}
