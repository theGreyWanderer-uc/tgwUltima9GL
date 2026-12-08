#ifndef U9FIX_MEM_H
#define U9FIX_MEM_H

#include <windows.h>
#include <stdint.h>

#ifndef U9CALL
#define U9CALL __attribute__((thiscall))
#endif

#define ACTOR_TABLE     0x0098F324u
#define ACTOR_RECORDS   0x0098F31Cu
#define ENTITY_TABLE    0x008515D0u
#define RECORD_STRIDE   0x13Cu
#define ACTOR_COUNT     512u
#define IMAGE_LO        0x00401000u
#define IMAGE_HI        0x00800000u

static uint32_t __attribute__((unused)) rd32(uintptr_t p) { return *(const volatile uint32_t *)p; }

#define U9READ_SLOTS 32
extern int      g_u9ReadCache;
extern unsigned g_u9ReadCalls, g_u9ReadAsked;
int u9_readable(uintptr_t p, unsigned n);
static inline int __attribute__((unused)) readable4(uintptr_t p) { return u9_readable(p, 4); }

static int __attribute__((unused)) is_actor_vtable(uintptr_t vt)
{
    return vt == 0x00748F08u || vt == 0x00747E28u;
}

#endif
