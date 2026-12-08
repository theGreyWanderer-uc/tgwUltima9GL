#ifndef U9GL_BENCH_H
#define U9GL_BENCH_H
#include <stdint.h>

enum {
    U9B_TEX_LOOKUPS,
    U9B_TEX_STEPS,
    U9B_FOG_LOOKUPS,
    U9B_CASTER_WALKS,
    U9B_CASTER_RUNS,
    U9B_SHADOW_DRAWS,
    U9B_STATE_CALLS,
    U9B_VQ_READABLE4,
    U9B_VQ_TEX,
    U9B_VQ_BACKGROUND,
    U9B_VQ_MOUSEMAP,
    U9B_VQ_HOOKS,
    U9B_GLQ_RECORDED,
    U9B_GLQ_BYTES,
    U9B_GLQ_PLAYS,
    U9B_GLQ_FORCED,
    U9B_CNT_N
};
extern unsigned g_u9bCount[U9B_CNT_N];
#define U9B_COUNT(c, n) (g_u9bCount[c] += (unsigned)(n))

enum {
    U9B_SEC_FLUSH,
    U9B_SEC_POST,
    U9B_SEC_CUBES,
    U9B_SEC_SUN,
    U9B_SEC_OVERLAY,
    U9B_SEC_SWAP,
    U9B_SEC_VQ,
    U9B_SEC_GLQ_PLAY,
    U9B_SEC_N
};
void u9bench_add(int sec, uint64_t qpcTicks);

unsigned long u9bench_vq(int counter, const void *p, void *mbi);


void u9bench_present_enter(void);
void u9bench_before_swap(int surfW, int surfH, int frameW, int frameH, int detached);
void u9bench_present_exit(void);

int u9bench_recording(void);

void u9bench_command(const char *arg, void (*out)(const char *fmt, ...));

#endif
