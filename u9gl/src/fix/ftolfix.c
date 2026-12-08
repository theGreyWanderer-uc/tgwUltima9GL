#include <windows.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "../common/patchmgr.h"
#include "../injection/config.h"
#include "ftolfix.h"

void u9log_line(const char *fmt, ...);

#include "ftolsites.inc"

#define FTOL_N (sizeof FTOL_SITES / sizeof FTOL_SITES[0])

static U9PatchSpec g_spec[FTOL_N];
static char        g_name[FTOL_N][24];
static unsigned    g_installed;

unsigned u9ftol_installed(void) { return g_installed; }

void u9ftol_install(void)
{
    static const uint8_t NOP7[7] = { 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t NOP5[5] = { 0x0F, 0x1F, 0x44, 0x00, 0x00 };
    static const uint8_t NOP3[3] = { 0x0F, 0x1F, 0x00 };
    unsigned i, refused = 0;

    if (!u9cfg_int("fix_ftol_sse3", 1)) {
        u9log_line("FTOL fix_ftol_sse3 = 0: the engine's float-to-int conversions left as they are");
        return;
    }
    if (!IsProcessorFeaturePresent(13 )) {
        u9log_line("FTOL no SSE3 on this processor: the engine's conversions left as they are");
        return;
    }
    for (i = 0; i < FTOL_N; i++) {
        const U9FtolSite *s = &FTOL_SITES[i];
        uint8_t b[28];
        unsigned fl = s->len - 22u;
        U9PatchSpec *sp = &g_spec[i];

        memcpy(b, NOP7, 7); memcpy(b + 7, NOP7, 7); memcpy(b + 14, NOP5, 5);
        memcpy(b + 19, s->orig + 19, fl);
        b[20] = (uint8_t)((b[20] & 0xC7u) | 0x08u);
        memcpy(b + 19 + fl, NOP3, 3);

        snprintf(g_name[i], sizeof g_name[i], "ftol 0x%08X", (unsigned)(0x00401000u + s->off));
        sp->name        = g_name[i];
        sp->mechanism   = U9PATCH_STUB;
        sp->target      = U9SYM_TEXT_START;
        sp->length      = s->len;
        sp->expected    = s->orig;
        sp->expectedLen = s->len;
        sp->flags       = U9PF_EXCLUSIVE;
        if (u9patch_install_bytes_at(sp, s->off, b, s->len)) g_installed++;
        else refused++;
    }
    u9log_line("FTOL %u of %u float-to-int conversions of the engine now use FISTTP (no control-word"
               " switching)%s", g_installed, (unsigned)FTOL_N,
               refused ? "; the rest refused, see the patch manifest" : "");
}
