#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "../injection/config.h"
#include "ftolfix.h"

void u9log_line(const char *fmt, ...);

/* The engine turns a float into an int (C's cast, truncating) with the old x87 recipe:
 *     fstcw [a]; mov ax,[a]; or ah,0xC; mov [b],ax; fldcw [b]; fistp [dst]; fldcw [a]
 * Two control-word loads per number stall the floating point unit, and the lighting code does eight
 * of them per vertex: about a third of the game thread's time in a town. SSE3's FISTTP truncates
 * whatever the control word says, so the same number comes out without touching the control word:
 * the six setup instructions and the restoring fldcw become no-ops and FISTP turns into FISTTP. */

#define NOP7 0x0F, 0x1F, 0x80, 0x00, 0x00, 0x00, 0x00
#define NOP5 0x0F, 0x1F, 0x44, 0x00, 0x00
#define NOP3 0x0F, 0x1F, 0x00

static int match_at(const unsigned char *p, const unsigned char *end, unsigned *fistpLen)
{
    unsigned char a, b;
    if (p + 19 + 6 + 3 > end) return 0;
    if (p[0] != 0x9B || p[1] != 0xD9 || p[2] != 0x7D) return 0;      /* fwait; fstcw [ebp+a] */
    a = p[3];
    if (p[4] != 0x9B) return 0;                                      /* fwait */
    if (p[5] != 0x66 || p[6] != 0x8B || p[7] != 0x45 || p[8] != a) return 0;   /* mov ax,[ebp+a] */
    if (p[9] != 0x80 || p[10] != 0xCC || p[11] != 0x0C) return 0;    /* or ah,0Ch */
    if (p[12] != 0x66 || p[13] != 0x89 || p[14] != 0x45) return 0;   /* mov [ebp+b],ax */
    b = p[15];
    if (p[16] != 0xD9 || p[17] != 0x6D || p[18] != b) return 0;      /* fldcw [ebp+b] */
    if (p[19] == 0xDB && p[20] == 0x5D) *fistpLen = 3;               /* fistp dword [ebp+d8] */
    else if (p[19] == 0xDB && p[20] == 0x9D) *fistpLen = 6;          /* fistp dword [ebp+d32] */
    else return 0;
    if (p[19 + *fistpLen] != 0xD9 || p[20 + *fistpLen] != 0x6D || p[21 + *fistpLen] != a) return 0;   /* fldcw [ebp+a] */
    return 1;
}

void u9ftol_install(void)
{
    static const unsigned char nop19[19] = { NOP7, NOP7, NOP5 };
    static const unsigned char nop3[3]   = { NOP3 };
    const unsigned char *base = (const unsigned char *)GetModuleHandleA(NULL);
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)base;
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_SECTION_HEADER *sec;
    unsigned i, patched = 0;
    DWORD old;
    unsigned char *text = NULL;
    SIZE_T size = 0;

    if (!u9cfg_int("fix_ftol_sse3", 1)) return;
    if (!IsProcessorFeaturePresent(13 /* PF_SSE3_INSTRUCTIONS_AVAILABLE */)) {
        u9log_line("FTOL no SSE3 on this processor - the x87 control word switching stays");
        return;
    }
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    nt = (const IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    sec = IMAGE_FIRST_SECTION(nt);
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (!memcmp(sec[i].Name, ".text", 6)) {
            text = (unsigned char *)(base + sec[i].VirtualAddress);
            size = sec[i].Misc.VirtualSize;
        }
    if (!text || !size) return;
    if (!VirtualProtect(text, size, PAGE_EXECUTE_READWRITE, &old)) {
        u9log_line("FTOL VirtualProtect on the code failed, err=%lu", GetLastError());
        return;
    }
    {
        unsigned char *p, *end = text + size;
        for (p = text; p + 28 <= end; p++) {
            unsigned fl;
            if (p[0] != 0x9B || !match_at(p, end, &fl)) continue;
            p[19 + 1] = (unsigned char)((p[19 + 1] & 0xC7u) | 0x08u);    /* fistp (/3) -> fisttp (/1) */
            p[19] = 0xDB;
            memcpy(p + 19 + fl, nop3, 3);
            memcpy(p, nop19, 19);
            patched++;
            p += 19 + fl + 2;
        }
    }
    FlushInstructionCache(GetCurrentProcess(), text, size);
    VirtualProtect(text, size, old, &old);
    u9log_line("FTOL %u float->int conversions of the engine now use FISTTP (no control word switching)", patched);
}
