#include <windows.h>
#include <stdint.h>
#include "../injection/config.h"
#include "../common/patchmgr.h"
#include "../common/symbols.h"
#include "leverfix.h"

void u9log_line(const char *fmt, ...);

/* The lever drive (process step 0x00632940, levers and switches such as type 3773) works in whole
 * degrees. Each frame it reads the lever's angle back from the model,
 *     pos = (int)(2 * acos(w) * 57.29578)          truncated
 * and moves it by
 *     step = (int)(frame_ms * 0.2)                 truncated, towards the target (0 or 60)
 * With a short game frame (5..10 ms) the step is 1 degree, and the read-back of an angle just written
 * comes out a hair below the whole number, so truncation takes that degree away again: the lever
 * stands still. Each further use starts another drive; with enough of them at once the lever gets
 * through (about ten clicks). Below 5 ms the step is 0 and it never moves.
 * The fix rounds the read-back to the nearest degree and gives every step at least one degree. */

static unsigned g_reads, g_rounded, g_steps, g_lifted;

static int64_t __attribute__((cdecl, used)) lever_read_c(double x)
{
    int64_t t = (int64_t)x;
    int64_t r = (int64_t)(x >= 0 ? x + 0.5 : x - 0.5);
    g_reads++;
    if (r != t) g_rounded++;
    return r;
}

static int64_t __attribute__((cdecl, used)) lever_step_c(double x)
{
    int64_t r = (int64_t)(x >= 0 ? x + 0.5 : x - 0.5);
    g_steps++;
    if (r == 0 && x != 0) { r = x > 0 ? 1 : -1; g_lifted++; }
    return r;
}

/* Same contract as the engine's ftol 0x00710E40: value in ST(0) (popped), result in EDX:EAX. */
void lever_read_stub(void);
void lever_step_stub(void);
__asm__(
    ".text\n"
    ".globl _lever_read_stub\n"
    "_lever_read_stub:\n"
    "    sub  $8, %esp\n"
    "    fstpl (%esp)\n"
    "    call _lever_read_c\n"
    "    add  $8, %esp\n"
    "    ret\n"
    ".globl _lever_step_stub\n"
    "_lever_step_stub:\n"
    "    sub  $8, %esp\n"
    "    fstpl (%esp)\n"
    "    call _lever_step_c\n"
    "    add  $8, %esp\n"
    "    ret\n");

static int g_on;

void u9lever_install(void)
{
    static const uint8_t expRead[5] = { 0xE8, 0x5E, 0xE4, 0x0D, 0x00 };
    static const uint8_t expDown[5] = { 0xE8, 0x2C, 0xE4, 0x0D, 0x00 };
    static const uint8_t expUp[5]   = { 0xE8, 0xED, 0xE3, 0x0D, 0x00 };
    static const U9PatchSpec specRead = {
        "LEVER_READBACK", U9PATCH_CALLSITE, U9SYM_LEVER_READBACK_CALL, 5, expRead, 5, U9PF_EXCLUSIVE
    };
    static const U9PatchSpec specDown = {
        "LEVER_STEP_DOWN", U9PATCH_CALLSITE, U9SYM_LEVER_STEP_DOWN_CALL, 5, expDown, 5, U9PF_EXCLUSIVE
    };
    static const U9PatchSpec specUp = {
        "LEVER_STEP_UP", U9PATCH_CALLSITE, U9SYM_LEVER_STEP_UP_CALL, 5, expUp, 5, U9PF_EXCLUSIVE
    };
    unsigned n = 0;

    if (!u9cfg_int("fix_lever_step", 1)) {
        u9log_line("LEVER fix off by config - levers keep the engine's truncating whole-degree drive");
        return;
    }
    if (u9patch_install(&specRead, (void *)lever_read_stub)) n++;
    if (u9patch_install(&specDown, (void *)lever_step_stub)) n++;
    if (u9patch_install(&specUp, (void *)lever_step_stub)) n++;
    g_on = n > 0;
    u9log_line("LEVER fix: %u of 3 call sites hooked - the drive's angle read-back is rounded,"
               " every step moves at least one degree", n);
}

void u9lever_report(void)
{
    if (!g_on) return;
    u9log_line("LEVER fix: %u angle read-backs (%u rounded up past truncation), %u steps (%u lifted from 0 to 1 degree)",
               g_reads, g_rounded, g_steps, g_lifted);
}
