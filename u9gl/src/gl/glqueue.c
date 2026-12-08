#include <windows.h>
#include <string.h>
#define U9GL_API_IMPL
#include "glapi.h"
#include "glqueue.h"
#include "bench.h"
#include "../common/lifecycle.h"
#include "../common/perfclock.h"
#include "../diag/log.h"
#include "../injection/config.h"

#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>

enum {
#define R0(N) OP_##N,
#define R1(N,a) OP_##N,
#define R2(N,a,b) OP_##N,
#define R3(N,a,b,c) OP_##N,
#define R4(N,a,b,c,d) OP_##N,
#define R5(N,a,b,c,d,e) OP_##N,
#define R6(N,a,b,c,d,e,f) OP_##N,
#include "glcalls.def"
#undef R0
#undef R1
#undef R2
#undef R3
#undef R4
#undef R5
#undef R6
#define EX1(N,s,a) OP_X_##N,
#define EX2(N,s,a,b) OP_X_##N,
#define EX3(N,s,a,b,c) OP_X_##N,
#define EX4(N,s,a,b,c,d) OP_X_##N,
#define EX5(N,s,a,b,c,d,e) OP_X_##N,
#include "glext.def"
#undef EX1
#undef EX2
#undef EX3
#undef EX4
#undef EX5
    OP_DrawArrays, OP_Call,
    OP_CallLists, OP_TexSubImage2D, OP_DrawBuffers, OP_Fogfv, OP_TexParameterfv, OP_UniformV, OP_DeleteTextures,
    OP_COUNT
};

#define REC_BYTES (32u << 20)
#define HDR 8u
#define RND(n) (((n) + 7u) & ~7u)

static unsigned char *g_rec;
static unsigned       g_recLen;
static int            g_recOn;
static unsigned long  g_nRec, g_nFlush, g_nSync, g_nTexCalls, g_nElemRec;
static unsigned long long g_nElemBytes;
static unsigned long long g_nBytes, g_nTexBytes, g_nArrBytes;
static unsigned long  g_nFrameBytes;

void u9q_flush(void);
static void q_overflow(void);

static void *rec_alloc(unsigned op, unsigned size)
{
    unsigned char *p;
    size = RND(size);
    if (g_recLen + HDR + size > REC_BYTES) q_overflow();
    p = g_rec + g_recLen;
    *(uint32_t *)p = op;
    g_recLen += HDR + size;
    g_nRec++;
    U9B_COUNT(U9B_GLQ_RECORDED, 1);
    U9B_COUNT(U9B_GLQ_BYTES, HDR + size);
    g_nBytes += HDR + size;
    g_nFrameBytes += HDR + size;
    return p + HDR;
}

#define R0(N) static void APIENTRY rec_##N(void) { rec_alloc(OP_##N, 0); }
#define R1(N,t1) typedef struct { t1 a; } A_##N; \
    static void APIENTRY rec_##N(t1 a) { A_##N *p = rec_alloc(OP_##N, sizeof *p); p->a = a; }
#define R2(N,t1,t2) typedef struct { t1 a; t2 b; } A_##N; \
    static void APIENTRY rec_##N(t1 a, t2 b) { A_##N *p = rec_alloc(OP_##N, sizeof *p); \
        p->a = a; p->b = b; }
#define R3(N,t1,t2,t3) typedef struct { t1 a; t2 b; t3 c; } A_##N; \
    static void APIENTRY rec_##N(t1 a, t2 b, t3 c) { A_##N *p = rec_alloc(OP_##N, sizeof *p); \
        p->a = a; p->b = b; p->c = c; }
#define R4(N,t1,t2,t3,t4) typedef struct { t1 a; t2 b; t3 c; t4 d; } A_##N; \
    static void APIENTRY rec_##N(t1 a, t2 b, t3 c, t4 d) { A_##N *p = rec_alloc(OP_##N, sizeof *p); \
        p->a = a; p->b = b; p->c = c; p->d = d; }
#define R5(N,t1,t2,t3,t4,t5) typedef struct { t1 a; t2 b; t3 c; t4 d; t5 e; } A_##N; \
    static void APIENTRY rec_##N(t1 a, t2 b, t3 c, t4 d, t5 e) { \
        A_##N *p = rec_alloc(OP_##N, sizeof *p); p->a = a; p->b = b; p->c = c; p->d = d; p->e = e; }
#define R6(N,t1,t2,t3,t4,t5,t6) typedef struct { t1 a; t2 b; t3 c; t4 d; t5 e; t6 f; } A_##N; \
    static void APIENTRY rec_##N(t1 a, t2 b, t3 c, t4 d, t5 e, t6 f) { \
        A_##N *p = rec_alloc(OP_##N, sizeof *p); \
        p->a = a; p->b = b; p->c = c; p->d = d; p->e = e; p->f = f; }
#include "glcalls.def"
#undef R0
#undef R1
#undef R2
#undef R3
#undef R4
#undef R5
#undef R6


#define EX1(N,s,t1) typedef struct { t1 a; } A_X_##N; typedef void (APIENTRY *F_X_##N)(t1); \
    static F_X_##N g_real_X_##N; \
    static void APIENTRY rec_X_##N(t1 a) { A_X_##N *p = rec_alloc(OP_X_##N, sizeof *p); p->a = a; }
#define EX2(N,s,t1,t2) typedef struct { t1 a; t2 b; } A_X_##N; typedef void (APIENTRY *F_X_##N)(t1,t2); \
    static F_X_##N g_real_X_##N; \
    static void APIENTRY rec_X_##N(t1 a, t2 b) { A_X_##N *p = rec_alloc(OP_X_##N, sizeof *p); p->a = a; p->b = b; }
#define EX3(N,s,t1,t2,t3) typedef struct { t1 a; t2 b; t3 c; } A_X_##N; typedef void (APIENTRY *F_X_##N)(t1,t2,t3); \
    static F_X_##N g_real_X_##N; \
    static void APIENTRY rec_X_##N(t1 a, t2 b, t3 c) { A_X_##N *p = rec_alloc(OP_X_##N, sizeof *p); \
        p->a = a; p->b = b; p->c = c; }
#define EX4(N,s,t1,t2,t3,t4) typedef struct { t1 a; t2 b; t3 c; t4 d; } A_X_##N; typedef void (APIENTRY *F_X_##N)(t1,t2,t3,t4); \
    static F_X_##N g_real_X_##N; \
    static void APIENTRY rec_X_##N(t1 a, t2 b, t3 c, t4 d) { A_X_##N *p = rec_alloc(OP_X_##N, sizeof *p); \
        p->a = a; p->b = b; p->c = c; p->d = d; }
#define EX5(N,s,t1,t2,t3,t4,t5) typedef struct { t1 a; t2 b; t3 c; t4 d; t5 e; } A_X_##N; \
    typedef void (APIENTRY *F_X_##N)(t1,t2,t3,t4,t5); static F_X_##N g_real_X_##N; \
    static void APIENTRY rec_X_##N(t1 a, t2 b, t3 c, t4 d, t5 e) { A_X_##N *p = rec_alloc(OP_X_##N, sizeof *p); \
        p->a = a; p->b = b; p->c = c; p->d = d; p->e = e; }
#include "glext.def"
#undef EX1
#undef EX2
#undef EX3
#undef EX4
#undef EX5

enum { ARR_VERTEX, ARR_COLOR, ARR_TEXCOORD, ARR_FOG, ARR_N };

typedef struct { const void *p; GLint size; GLenum type; GLsizei stride; int on; } Arr;

static Arr g_arr[ARR_N];
static Arr g_arrStack[8][ARR_N];
static int g_arrDepth;
typedef void (APIENTRY *FogPtrFn)(GLenum, GLsizei, const GLvoid *);
static FogPtrFn g_realFogPtr;

static int arr_index(GLenum cap)
{
    switch (cap) {
    case 0x8074: return ARR_VERTEX;
    case 0x8076: return ARR_COLOR;
    case 0x8078: return ARR_TEXCOORD;
    case 0x8457: return ARR_FOG;
    }
    return -1;
}

static unsigned type_bytes(GLenum t)
{
    switch (t) {
    case 0x1400: case 0x1401: return 1;
    case 0x1402: case 0x1403: return 2;
    case 0x140A: return 8;
    }
    return 4;
}

static void set_real_pointer(int k, GLint size, GLenum type, GLsizei stride, const void *p)
{
    switch (k) {
    case ARR_VERTEX:   u9gl_real.VertexPointer(size, type, stride, p); break;
    case ARR_COLOR:    u9gl_real.ColorPointer(size, type, stride, p); break;
    case ARR_TEXCOORD: u9gl_real.TexCoordPointer(size, type, stride, p); break;
    case ARR_FOG:      if (g_realFogPtr) g_realFogPtr(type, stride, p); break;
    }
}

static void APIENTRY hook_VertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{ g_arr[ARR_VERTEX].size = size; g_arr[ARR_VERTEX].type = type; g_arr[ARR_VERTEX].stride = stride; g_arr[ARR_VERTEX].p = p; }
static void APIENTRY hook_ColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{ g_arr[ARR_COLOR].size = size; g_arr[ARR_COLOR].type = type; g_arr[ARR_COLOR].stride = stride; g_arr[ARR_COLOR].p = p; }
static void APIENTRY hook_TexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p)
{ g_arr[ARR_TEXCOORD].size = size; g_arr[ARR_TEXCOORD].type = type; g_arr[ARR_TEXCOORD].stride = stride; g_arr[ARR_TEXCOORD].p = p; }
static void APIENTRY hook_FogCoordPointer(GLenum type, GLsizei stride, const GLvoid *p)
{ g_arr[ARR_FOG].size = 1; g_arr[ARR_FOG].type = type; g_arr[ARR_FOG].stride = stride; g_arr[ARR_FOG].p = p; }

static void APIENTRY hook_EnableClientState(GLenum cap)
{ int k = arr_index(cap); if (k >= 0) g_arr[k].on = 1; rec_EnableClientState(cap); }
static void APIENTRY hook_DisableClientState(GLenum cap)
{ int k = arr_index(cap); if (k >= 0) g_arr[k].on = 0; rec_DisableClientState(cap); }
static void APIENTRY hook_PushClientAttrib(GLbitfield mask)
{
    if (g_arrDepth < 8) memcpy(g_arrStack[g_arrDepth], g_arr, sizeof g_arr);
    g_arrDepth++;
    rec_PushClientAttrib(mask);
}
static void APIENTRY hook_PopClientAttrib(void)
{
    if (g_arrDepth > 0) {
        g_arrDepth--;
        if (g_arrDepth < 8) memcpy(g_arr, g_arrStack[g_arrDepth], sizeof g_arr);
    }
    rec_PopClientAttrib();
}

static void apply_real_pointers(void)
{
    int k;
    for (k = 0; k < ARR_N; k++)
        if (g_arr[k].p) set_real_pointer(k, g_arr[k].size, g_arr[k].type, g_arr[k].stride, g_arr[k].p);
}

static uintptr_t g_regBase, g_regEnd;
static int g_unstable;
static unsigned long long g_nRefBytes;
void u9q_region(const void *base, unsigned bytes)
{ g_regBase = (uintptr_t)base; g_regEnd = base ? (uintptr_t)base + bytes : 0; }
void u9q_stable_off(void) { g_unstable++; }
void u9q_stable_on(void)  { if (g_unstable > 0) g_unstable--; }

typedef struct { GLenum mode; GLint first; GLsizei count; uint32_t mask; } DrawHdr;

static void note_forced(const char *what, unsigned arg, uintptr_t site);
#define FORCE(what, arg) do { note_forced((what), (unsigned)(arg), \
                                          (uintptr_t)__builtin_return_address(0)); u9q_flush(); } while (0)

typedef struct { GLint size; GLenum type; GLsizei stride; uint32_t offset, group, pad; } ArrHdr;
typedef struct { uint32_t bytes, stride; } GrpHdr;

static unsigned elem_at(const void *ind, GLenum type, unsigned i)
{
    if (type == 0x1405) return ((const GLuint *)ind)[i];
    if (type == 0x1403) return ((const GLushort *)ind)[i];
    return ((const GLubyte *)ind)[i];
}

static inline __attribute__((always_inline))
void record_draw(GLenum mode, GLint first, GLsizei count, const void *ind, GLenum itype)
{
    unsigned eb[ARR_N], st[ARR_N], grp[ARR_N], mask = 0, ng = 0, total, k, j;
    uintptr_t glo[ARR_N], ghi[ARR_N];
    unsigned gst[ARR_N], gbytes[ARR_N], gref[ARR_N];
    unsigned char *p, *q;
    DrawHdr h;
    if (count <= 0) return;
    for (k = 0; k < ARR_N; k++) {
        if (!g_arr[k].on || !g_arr[k].p) continue;
        eb[k] = (unsigned)g_arr[k].size * type_bytes(g_arr[k].type);
        st[k] = g_arr[k].stride ? (unsigned)g_arr[k].stride : eb[k];
        mask |= 1u << k;
        for (j = 0; j < ng; j++) {
            uintptr_t b = (uintptr_t)g_arr[k].p;
            if (gst[j] == st[k] && b + st[k] > glo[j] && b < glo[j] + st[k]) break;
        }
        if (j == ng) {
            glo[j] = (uintptr_t)g_arr[k].p;
            ghi[j] = glo[j] + eb[k];
            gst[j] = st[k];
            ng++;
        } else {
            uintptr_t b = (uintptr_t)g_arr[k].p;
            if (b < glo[j]) glo[j] = b;
            if (b + eb[k] > ghi[j]) ghi[j] = b + eb[k];
        }
        grp[k] = j;
    }
    total = sizeof(DrawHdr);
    for (k = 0; k < ARR_N; k++) if (mask & (1u << k)) total += sizeof(ArrHdr);
    for (j = 0; j < ng; j++) {
        gbytes[j] = (unsigned)(count - 1) * gst[j] + (unsigned)(ghi[j] - glo[j]);
        {
            uintptr_t a = glo[j] + (uintptr_t)first * gst[j];
            gref[j] = !ind && g_regBase && !g_unstable && a >= g_regBase && a + gbytes[j] <= g_regEnd;
        }
        if (gref[j]) {
            total += sizeof(GrpHdr) + 8;
            g_nRefBytes += gbytes[j];
        } else {
            total += sizeof(GrpHdr) + RND(gbytes[j]);
        }
    }
    if (HDR + RND(total) > REC_BYTES) {
        if (ind) {
            FORCE("DrawElements (too big)", 0);
            apply_real_pointers();
            u9gl_real.DrawElements(mode, count, itype, ind);
        } else {
            FORCE("DrawArrays (too big)", 0);
            apply_real_pointers();
            u9gl_real.DrawArrays(mode, first, count);
        }
        return;
    }
    if (ind) { g_nElemRec++; g_nElemBytes += total; }
    g_nArrBytes += total;
    p = rec_alloc(OP_DrawArrays, total);
    h.mode = mode; h.first = ind ? 0 : first; h.count = count; h.mask = mask;
    memcpy(p, &h, sizeof h);
    q = p + sizeof h;
    for (k = 0; k < ARR_N; k++) {
        ArrHdr a;
        if (!(mask & (1u << k))) continue;
        a.size = g_arr[k].size; a.type = g_arr[k].type; a.stride = g_arr[k].stride;
        a.offset = (unsigned)((uintptr_t)g_arr[k].p - glo[grp[k]]);
        a.group = grp[k]; a.pad = 0;
        memcpy(q, &a, sizeof a);
        q += sizeof a;
    }
    for (j = 0; j < ng; j++) {
        GrpHdr gh;
        gh.bytes = gref[j] ? 0xFFFFFFFFu : gbytes[j]; gh.stride = gst[j];
        memcpy(q, &gh, sizeof gh);
        q += sizeof gh;
        if (gref[j]) {
            unsigned long long v = (unsigned long long)(glo[j] + (uintptr_t)first * gst[j]);
            memcpy(q, &v, 8);
            q += 8;
        } else if (ind) {
            unsigned span = (unsigned)(ghi[j] - glo[j]), i;
            const char *src = (const char *)glo[j];
            for (i = 0; i < (unsigned)count; i++)
                memcpy(q + (size_t)i * gst[j], src + (size_t)elem_at(ind, itype, i) * gst[j], span);
            q += RND(gbytes[j]);
        } else {
            memcpy(q, (const char *)glo[j] + (size_t)first * gst[j], gbytes[j]);
            q += RND(gbytes[j]);
        }
    }
}

static void APIENTRY hook_DrawArrays(GLenum mode, GLint first, GLsizei count)
{
    record_draw(mode, first, count, NULL, 0);
}

typedef struct { void (*fn)(unsigned long); unsigned long arg; } CallHdr;
void u9q_call(void (*fn)(unsigned long), unsigned long arg)
{
    CallHdr *c;
    if (!g_recOn) { fn(arg); return; }
    c = rec_alloc(OP_Call, sizeof *c);
    c->fn = fn; c->arg = arg;
}

static void APIENTRY hook_DrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *ind)
{
    if (count <= 0) return;
    if (ind && (type == 0x1401 || type == 0x1403 || type == 0x1405)) {
        record_draw(mode, 0, count, ind, type);
        return;
    }
    FORCE("DrawElements", type);
    apply_real_pointers();
    u9gl_real.DrawElements(mode, count, type, ind);
}


typedef struct {
    GLfloat cc[4];
    GLint   depthFunc;
    GLint   sc[4];
    int     scTest;
    GLenum  db[8];
} Track;

typedef struct { GLuint id; GLenum b[8]; } FboDb;

static Track  g_t;
static Track  g_tStack[32];
static unsigned g_tMask[32];
static int    g_tDepth;
static FboDb  g_fdb[16];
static int    g_fdbN;
static GLuint g_curFbo;
static int    g_verify;
static unsigned g_verifyBad;

static FboDb *fdb_find(GLuint id)
{
    int i;
    for (i = 0; i < g_fdbN; i++)
        if (g_fdb[i].id == id) return &g_fdb[i];
    if (g_fdbN < 16) {
        FboDb *f = &g_fdb[g_fdbN++];
        memset(f, 0, sizeof *f);
        f->id = id;
        f->b[0] = id ? 0x8CE0 : 0x0405;
        return f;
    }
    return &g_fdb[15];
}

static void db_set(const GLenum *b, int n)
{
    FboDb *f = fdb_find(g_curFbo);
    int i;
    for (i = 0; i < 8; i++) f->b[i] = i < n ? b[i] : 0;
}


static void APIENTRY hook_ClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a)
{ g_t.cc[0] = r; g_t.cc[1] = g; g_t.cc[2] = b; g_t.cc[3] = a; rec_ClearColor(r, g, b, a); }
static void APIENTRY hook_Scissor(GLint x, GLint y, GLsizei w, GLsizei h)
{ g_t.sc[0] = x; g_t.sc[1] = y; g_t.sc[2] = w; g_t.sc[3] = h; rec_Scissor(x, y, w, h); }
static void APIENTRY hook_Enable(GLenum cap)
{ if (cap == 0x0C11) g_t.scTest = 1; rec_Enable(cap); }
static void APIENTRY hook_Disable(GLenum cap)
{ if (cap == 0x0C11) g_t.scTest = 0; rec_Disable(cap); }
static void APIENTRY hook_DepthFunc(GLenum f)
{ g_t.depthFunc = (GLint)f; rec_DepthFunc(f); }
static void APIENTRY hook_DrawBuffer(GLenum m)
{ GLenum one[1]; one[0] = m; db_set(one, 1); rec_DrawBuffer(m); }

static void APIENTRY hook_PushAttrib(GLbitfield mask)
{
    if (g_tDepth < 32) {
        g_tStack[g_tDepth] = g_t;
        memcpy(g_tStack[g_tDepth].db, fdb_find(g_curFbo)->b, sizeof g_t.db);
        g_tMask[g_tDepth] = mask;
    }
    g_tDepth++;
    rec_PushAttrib(mask);
}

static void APIENTRY hook_PopAttrib(void)
{
    if (g_tDepth > 0) {
        g_tDepth--;
        if (g_tDepth < 32) {
            const Track *o = &g_tStack[g_tDepth];
            unsigned m = g_tMask[g_tDepth];
            if (m & 0x4000u) { memcpy(g_t.cc, o->cc, sizeof g_t.cc); memcpy(fdb_find(g_curFbo)->b, o->db, sizeof o->db); }
            if (m & 0x100u) g_t.depthFunc = o->depthFunc;
            if (m & (0x2000u | 0x80000u)) g_t.scTest = o->scTest;
            if (m & 0x80000u) memcpy(g_t.sc, o->sc, sizeof g_t.sc);
        }
    }
    rec_PopAttrib();
}

static void APIENTRY hook_BindFramebuffer(GLenum target, GLuint fbo)
{
    if (target == 0x8D40 || target == 0x8CA9) g_curFbo = fbo;
    rec_X_BindFramebuffer(target, fbo);
}

static void verify_note(const char *what, long shadow, long real)
{
    if (g_verifyBad++ < 12)
        u9log_line("GLQ VERIFY %s: shadow %ld, driver %ld", what, shadow, real);
}

static void APIENTRY hook_GetIntegerv(GLenum pname, GLint *out)
{
    GLint v[4];
    int n = 0;
    if (pname >= 0x8825 && pname <= 0x882C) { v[0] = (GLint)fdb_find(g_curFbo)->b[pname - 0x8825]; n = 1; }
    else if (pname == 0x0B74) { v[0] = g_t.depthFunc; n = 1; }
    else if (pname == 0x8CA6) { v[0] = (GLint)g_curFbo; n = 1; }
    else if (pname == 0x0C10) { memcpy(v, g_t.sc, sizeof v); n = 4; }
    if (!n) { FORCE("GetIntegerv", pname); u9gl_real.GetIntegerv(pname, out); return; }
    if (g_verify) {
        GLint r[4] = { 0, 0, 0, 0 };
        int k;
        FORCE("GetIntegerv (verify)", pname);
        u9gl_real.GetIntegerv(pname, r);
        for (k = 0; k < n; k++)
            if (r[k] != v[k]) { verify_note("GetIntegerv", v[k], r[k]); break; }
        memcpy(out, r, (size_t)n * sizeof(GLint));
        return;
    }
    memcpy(out, v, (size_t)n * sizeof(GLint));
}

static void APIENTRY hook_GetFloatv(GLenum pname, GLfloat *out)
{
    if (pname != 0x0C22) { FORCE("GetFloatv", pname); u9gl_real.GetFloatv(pname, out); return; }
    if (g_verify) {
        GLfloat r[4];
        int k;
        FORCE("GetFloatv (verify)", pname);
        u9gl_real.GetFloatv(pname, r);
        for (k = 0; k < 4; k++)
            if (r[k] != g_t.cc[k]) { verify_note("clear colour x1000", (long)(g_t.cc[k] * 1000.0f), (long)(r[k] * 1000.0f)); break; }
        memcpy(out, r, sizeof r);
        return;
    }
    memcpy(out, g_t.cc, sizeof g_t.cc);
}

static GLboolean APIENTRY hook_IsEnabled(GLenum cap)
{
    if (cap != 0x0C11) { FORCE("IsEnabled", cap); return u9gl_real.IsEnabled(cap); }
    if (g_verify) {
        GLboolean r;
        FORCE("IsEnabled (verify)", cap);
        r = u9gl_real.IsEnabled(cap);
        if ((r != 0) != (g_t.scTest != 0)) verify_note("IsEnabled(SCISSOR_TEST)", g_t.scTest, r);
        return r;
    }
    return g_t.scTest ? GL_TRUE : GL_FALSE;
}

static void track_init(void)
{
    GLint v[4] = { 0, 0, 0, 0 };
    int i;
    u9gl_real.GetFloatv(0x0C22, g_t.cc);
    u9gl_real.GetIntegerv(0x0B74, &g_t.depthFunc);
    u9gl_real.GetIntegerv(0x0C10, g_t.sc);
    g_t.scTest = u9gl_real.IsEnabled(0x0C11) ? 1 : 0;
    u9gl_real.GetIntegerv(0x8CA6, v);
    g_curFbo = (GLuint)v[0];
    {
        FboDb *f = fdb_find(g_curFbo);
        for (i = 0; i < 8; i++) {
            GLint b = 0;
            u9gl_real.GetIntegerv(0x8825 + i, &b);
            f->b[i] = (GLenum)b;
        }
    }
    g_verify = u9cfg_int("gl_record_verify", 0);
}

static int g_unpackAlign = 4, g_unpackRow;
static int g_unpackBad;

typedef void (APIENTRY *DrawBuffersFn)(GLsizei, const GLenum *);
typedef void (APIENTRY *UniformVFn)(GLint, GLsizei, const GLfloat *);
static DrawBuffersFn g_realDrawBuffers;
static UniformVFn    g_realUniformV[5];

static int rec_data(unsigned op, const void *hdr, unsigned hsz, const void *data, unsigned nbytes)
{
    unsigned total = RND(hsz) + RND(nbytes);
    unsigned char *p;
    if (HDR + total > REC_BYTES) return 0;
    p = rec_alloc(op, total);
    memcpy(p, hdr, hsz);
    if (nbytes) memcpy(p + RND(hsz), data, nbytes);
    return 1;
}

static void APIENTRY hook_PixelStorei(GLenum pname, GLint v)
{
    switch (pname) {
    case 0x0CF5: g_unpackAlign = v; break;
    case 0x0CF2: g_unpackRow = v; break;
    case 0x0CF3: case 0x0CF4: g_unpackBad = v != 0; break;
    }
    rec_PixelStorei(pname, v);
}

static unsigned list_type_bytes(GLenum t)
{
    switch (t) {
    case 0x1407: return 2;
    case 0x1408: return 3;
    case 0x1409: return 4;
    }
    return type_bytes(t);
}

static void APIENTRY hook_CallLists(GLsizei n, GLenum type, const GLvoid *lists)
{
    struct { GLsizei n; GLenum type; uint32_t bytes, pad; } h;
    h.n = n; h.type = type; h.pad = 0;
    h.bytes = n > 0 ? (unsigned)n * list_type_bytes(type) : 0;
    if (n > 0 && lists && rec_data(OP_CallLists, &h, sizeof h, lists, h.bytes)) return;
    FORCE("CallLists", 0);
    u9gl_real.CallLists(n, type, lists);
}

static unsigned pixel_bytes(GLenum format, GLenum type)
{
    unsigned comps;
    switch (type) {
    case 0x8032: return 1;
    case 0x8033: case 0x8034: case 0x8363: case 0x8364: case 0x8365: case 0x8366: return 2;
    case 0x8035: case 0x8036: case 0x8367: case 0x8368: return 4;
    }
    switch (format) {
    case 0x1906: case 0x1909: case 0x1902: case 0x1903: comps = 1; break;
    case 0x190A: case 0x8227: comps = 2; break;
    case 0x1907: case 0x80E0: comps = 3; break;
    case 0x1908: case 0x80E1: comps = 4; break;
    default: return 0;
    }
    if (type != 0x1400 && type != 0x1401 && type != 0x1402 && type != 0x1403 &&
        type != 0x1404 && type != 0x1405 && type != 0x1406) return 0;
    return comps * type_bytes(type);
}

static void APIENTRY hook_TexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei w,
                                        GLsizei h, GLenum format, GLenum type, const GLvoid *pixels)
{
    struct { GLenum target; GLint level, x, y; GLsizei w, h; GLenum format, type; uint32_t bytes, pad; } hd;
    unsigned pb = pixel_bytes(format, type);
    if (pixels && pb && w > 0 && h > 0 && !g_unpackBad && g_unpackAlign > 0) {
        unsigned al = (unsigned)g_unpackAlign;
        unsigned rowPix = g_unpackRow > 0 ? (unsigned)g_unpackRow : (unsigned)w;
        unsigned stride = (rowPix * pb + al - 1) / al * al;
        hd.target = target; hd.level = level; hd.x = x; hd.y = y; hd.w = w; hd.h = h;
        hd.format = format; hd.type = type; hd.pad = 0;
        hd.bytes = (unsigned)(h - 1) * stride + (unsigned)w * pb;
        if (rec_data(OP_TexSubImage2D, &hd, sizeof hd, pixels, hd.bytes)) { g_nTexBytes += hd.bytes; g_nTexCalls++; return; }
    }
    FORCE("TexSubImage2D", 0);
    u9gl_real.TexSubImage2D(target, level, x, y, w, h, format, type, pixels);
}

static void APIENTRY hook_Fogfv(GLenum pname, const GLfloat *v)
{
    struct { GLenum pname; uint32_t bytes; } h;
    h.pname = pname;
    h.bytes = (pname == 0x0B66 ? 4 : 1) * 4u;
    if (v && rec_data(OP_Fogfv, &h, sizeof h, v, h.bytes)) return;
    FORCE("Fogfv", pname);
    u9gl_real.Fogfv(pname, v);
}

static void APIENTRY hook_TexParameterfv(GLenum target, GLenum pname, const GLfloat *v)
{
    struct { GLenum target, pname; uint32_t bytes, pad; } h;
    h.target = target; h.pname = pname; h.pad = 0;
    h.bytes = (pname == 0x1004 ? 4 : 1) * 4u;
    if (v && rec_data(OP_TexParameterfv, &h, sizeof h, v, h.bytes)) return;
    FORCE("TexParameterfv", pname);
    u9gl_real.TexParameterfv(target, pname, v);
}

static void APIENTRY hook_DrawBuffers(GLsizei n, const GLenum *bufs)
{
    struct { GLsizei n; uint32_t bytes; } h;
    if (n > 0 && bufs) db_set(bufs, n > 8 ? 8 : n);
    h.n = n;
    h.bytes = n > 0 ? (unsigned)n * 4u : 0;
    if (n > 0 && bufs && rec_data(OP_DrawBuffers, &h, sizeof h, bufs, h.bytes)) return;
    FORCE("DrawBuffers", 0);
    if (g_realDrawBuffers) g_realDrawBuffers(n, bufs);
}

typedef struct { GLint kind; GLint loc; GLsizei count; uint32_t bytes; } UniVHdr;

static inline __attribute__((always_inline)) void uniform_v(int kind, GLint loc, GLsizei count, const GLfloat *v)
{
    UniVHdr h;
    h.kind = kind; h.loc = loc; h.count = count;
    h.bytes = count > 0 ? (unsigned)count * (unsigned)kind * 4u : 0;
    if (count > 0 && v && rec_data(OP_UniformV, &h, sizeof h, v, h.bytes)) return;
    FORCE("Uniform*fv", kind);
    if (g_realUniformV[kind]) g_realUniformV[kind](loc, count, v);
}
static void APIENTRY hook_Uniform1fv(GLint l, GLsizei c, const GLfloat *v) { uniform_v(1, l, c, v); }
static void APIENTRY hook_Uniform2fv(GLint l, GLsizei c, const GLfloat *v) { uniform_v(2, l, c, v); }
static void APIENTRY hook_Uniform3fv(GLint l, GLsizei c, const GLfloat *v) { uniform_v(3, l, c, v); }
static void APIENTRY hook_Uniform4fv(GLint l, GLsizei c, const GLfloat *v) { uniform_v(4, l, c, v); }

static GLuint g_nextTex;

static void APIENTRY hook_GenTextures(GLsizei n, GLuint *tex)
{
    GLsizei i;
    for (i = 0; i < n; i++) tex[i] = g_nextTex++;
}

static void APIENTRY hook_DeleteTextures(GLsizei n, const GLuint *tex)
{
    struct { GLsizei n; uint32_t bytes; } h;
    h.n = n;
    h.bytes = n > 0 ? (unsigned)n * 4u : 0;
    if (n > 0 && tex && rec_data(OP_DeleteTextures, &h, sizeof h, tex, h.bytes)) return;
    FORCE("DeleteTextures", 0);
    u9gl_real.DeleteTextures(n, tex);
}

static void replay_buf_(unsigned char *buf, unsigned len);
static void replay_buf(unsigned char *buf, unsigned len)
{
    uint64_t t0 = u9perf_now();
    U9B_COUNT(U9B_GLQ_PLAYS, 1);
    replay_buf_(buf, len);
    u9bench_add(U9B_SEC_GLQ_PLAY, u9perf_now() - t0);
}

static void replay_buf_(unsigned char *buf, unsigned len)
{
    unsigned char *d = buf, *end = buf + len;
    g_nFlush++;
    while (d < end) {
        uint32_t op = *(uint32_t *)d;
        d += HDR;
        switch (op) {
#define R0(N) case OP_##N: u9gl_real.N(); break;
#define R1(N,t1) case OP_##N: { A_##N *p = (void *)d; u9gl_real.N(p->a); d += RND(sizeof *p); break; }
#define R2(N,t1,t2) case OP_##N: { A_##N *p = (void *)d; u9gl_real.N(p->a, p->b); d += RND(sizeof *p); break; }
#define R3(N,t1,t2,t3) case OP_##N: { A_##N *p = (void *)d; u9gl_real.N(p->a, p->b, p->c); d += RND(sizeof *p); break; }
#define R4(N,t1,t2,t3,t4) case OP_##N: { A_##N *p = (void *)d; u9gl_real.N(p->a, p->b, p->c, p->d); d += RND(sizeof *p); break; }
#define R5(N,t1,t2,t3,t4,t5) case OP_##N: { A_##N *p = (void *)d; u9gl_real.N(p->a, p->b, p->c, p->d, p->e); d += RND(sizeof *p); break; }
#define R6(N,t1,t2,t3,t4,t5,t6) case OP_##N: { A_##N *p = (void *)d; u9gl_real.N(p->a, p->b, p->c, p->d, p->e, p->f); d += RND(sizeof *p); break; }
#include "glcalls.def"
#undef R0
#undef R1
#undef R2
#undef R3
#undef R4
#undef R5
#undef R6

#define EX1(N,s,t1) case OP_X_##N: { A_X_##N *p = (void *)d; if (g_real_X_##N) g_real_X_##N(p->a); d += RND(sizeof *p); break; }
#define EX2(N,s,t1,t2) case OP_X_##N: { A_X_##N *p = (void *)d; if (g_real_X_##N) g_real_X_##N(p->a, p->b); d += RND(sizeof *p); break; }
#define EX3(N,s,t1,t2,t3) case OP_X_##N: { A_X_##N *p = (void *)d; if (g_real_X_##N) g_real_X_##N(p->a, p->b, p->c); d += RND(sizeof *p); break; }
#define EX4(N,s,t1,t2,t3,t4) case OP_X_##N: { A_X_##N *p = (void *)d; if (g_real_X_##N) g_real_X_##N(p->a, p->b, p->c, p->d); d += RND(sizeof *p); break; }
#define EX5(N,s,t1,t2,t3,t4,t5) case OP_X_##N: { A_X_##N *p = (void *)d; if (g_real_X_##N) g_real_X_##N(p->a, p->b, p->c, p->d, p->e); d += RND(sizeof *p); break; }
#include "glext.def"
#undef EX1
#undef EX2
#undef EX3
#undef EX4
#undef EX5
        case OP_Call: {
            CallHdr c;
            memcpy(&c, d, sizeof c);
            c.fn(c.arg);
            d += RND(sizeof c);
            break;
        }
        case OP_DrawArrays: {
            DrawHdr h;
            ArrHdr ah[ARR_N];
            const unsigned char *gdata[ARR_N];
            unsigned gstride[ARR_N];
            unsigned char *q = d + sizeof h;
            unsigned ng = 0;
            int k;
            memcpy(&h, d, sizeof h);
            for (k = 0; k < ARR_N; k++) {
                if (!(h.mask & (1u << k))) continue;
                memcpy(&ah[k], q, sizeof ah[k]);
                q += sizeof ah[k];
                if (ah[k].group + 1 > ng) ng = ah[k].group + 1;
            }
            {
                unsigned j;
                for (j = 0; j < ng; j++) {
                    GrpHdr gh;
                    memcpy(&gh, q, sizeof gh);
                    q += sizeof gh;
                    gstride[j] = gh.stride;
                    if (gh.bytes == 0xFFFFFFFFu) {
                        unsigned long long v;
                        memcpy(&v, q, 8);
                        gdata[j] = (const unsigned char *)(uintptr_t)v;
                        q += 8;
                    } else {
                        gdata[j] = q;
                        q += RND(gh.bytes);
                    }
                }
            }
            for (k = 0; k < ARR_N; k++) {
                if (!(h.mask & (1u << k))) continue;
                set_real_pointer(k, ah[k].size, ah[k].type, ah[k].stride,
                                 gdata[ah[k].group] + ah[k].offset - (size_t)h.first * gstride[ah[k].group]);
            }
            u9gl_real.DrawArrays(h.mode, h.first, h.count);
            d = q;
            break;
        }
        case OP_CallLists: {
            struct { GLsizei n; GLenum type; uint32_t bytes, pad; } h;
            memcpy(&h, d, sizeof h);
            u9gl_real.CallLists(h.n, h.type, d + RND(sizeof h));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        case OP_TexSubImage2D: {
            struct { GLenum target; GLint level, x, y; GLsizei w, h; GLenum format, type; uint32_t bytes, pad; } h;
            memcpy(&h, d, sizeof h);
            u9gl_real.TexSubImage2D(h.target, h.level, h.x, h.y, h.w, h.h, h.format, h.type, d + RND(sizeof h));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        case OP_DrawBuffers: {
            struct { GLsizei n; uint32_t bytes; } h;
            memcpy(&h, d, sizeof h);
            if (g_realDrawBuffers) g_realDrawBuffers(h.n, (const GLenum *)(d + RND(sizeof h)));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        case OP_Fogfv: {
            struct { GLenum pname; uint32_t bytes; } h;
            memcpy(&h, d, sizeof h);
            u9gl_real.Fogfv(h.pname, (const GLfloat *)(d + RND(sizeof h)));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        case OP_TexParameterfv: {
            struct { GLenum target, pname; uint32_t bytes, pad; } h;
            memcpy(&h, d, sizeof h);
            u9gl_real.TexParameterfv(h.target, h.pname, (const GLfloat *)(d + RND(sizeof h)));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        case OP_UniformV: {
            UniVHdr h;
            memcpy(&h, d, sizeof h);
            if (g_realUniformV[h.kind]) g_realUniformV[h.kind](h.loc, h.count, (const GLfloat *)(d + RND(sizeof h)));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        case OP_DeleteTextures: {
            struct { GLsizei n; uint32_t bytes; } h;
            memcpy(&h, d, sizeof h);
            u9gl_real.DeleteTextures(h.n, (const GLuint *)(d + RND(sizeof h)));
            d += RND(sizeof h) + RND(h.bytes);
            break;
        }
        default:
            u9log_line("GLQ unknown op %u in the buffer - dropped the rest", (unsigned)op);
            return;
        }
    }
}

HDC   u9gl_device_context(void);
HGLRC u9gl_render_context(void);

enum { OWN_GAME, OWN_WORKER };

typedef struct { unsigned char *buf; unsigned len; int swap, release; LONGLONG kick; } Job;

static int            g_async;
static int            g_owner = OWN_GAME;
static unsigned char *g_bufs[2];
static int            g_bufCur;
static HANDLE         g_wThread, g_evWork, g_evDone;
static HDC            g_wDc;
static HGLRC          g_wRc;
static Job            g_job;
static unsigned long  g_kicked, g_consumed;
static volatile LONG  g_workFailed;
static LARGE_INTEGER  g_qpf;

static double         g_workBusyUs, g_waitUs;
static unsigned long  g_nTakeBack, g_nSwaps;
static double         g_startLatUs, g_jobMaxUs;
static unsigned long  g_waitBucket[5], g_nJobs;
static double         g_waitMaxUs;
static unsigned long  g_nOverflow;
static volatile LONG  g_wQuit;

static DWORD WINAPI render_worker(LPVOID unused)
{
    int has = 0;
    (void)unused;
    for (;;) {
        Job j;
        LARGE_INTEGER t0, t1;
        WaitForSingleObject(g_evWork, INFINITE);
        if (g_wQuit) { if (has) wglMakeCurrent(NULL, NULL); SetEvent(g_evDone); return 0; }
        j = g_job;
        QueryPerformanceCounter(&t0);
        g_startLatUs += (double)(t0.QuadPart - j.kick) * 1e6 / (double)g_qpf.QuadPart;
        if (!has && !g_workFailed) {
            has = wglMakeCurrent(g_wDc, g_wRc) ? 1 : 0;
            if (!has) InterlockedExchange(&g_workFailed, (LONG)GetLastError() | 0x10000);
        }
        if (has) {
            if (j.len) replay_buf(j.buf, j.len);
            if (j.swap) SwapBuffers(g_wDc);
            if (j.release) { wglMakeCurrent(NULL, NULL); has = 0; }
        }
        QueryPerformanceCounter(&t1);
        {
            double us = (double)(t1.QuadPart - t0.QuadPart) * 1e6 / (double)g_qpf.QuadPart;
            g_workBusyUs += us;
            if (us > g_jobMaxUs) g_jobMaxUs = us;
            g_nJobs++;
        }
        SetEvent(g_evDone);
    }
    return 0;
}

static void wait_idle(void)
{
    while (g_consumed < g_kicked) {
        LARGE_INTEGER a, b;
        HANDLE hs[2];
        DWORD  w;
        hs[0] = g_evDone; hs[1] = g_wThread;
        QueryPerformanceCounter(&a);
        w = WaitForMultipleObjects(2, hs, FALSE, INFINITE);
        QueryPerformanceCounter(&b);
        if (w != WAIT_OBJECT_0) {
            g_consumed = g_kicked;
            InterlockedExchange(&g_workFailed, 0x10000 | 1);
            break;
        }
        {
            double us = (double)(b.QuadPart - a.QuadPart) * 1e6 / (double)g_qpf.QuadPart;
            g_waitUs += us;
            if (us > g_waitMaxUs) g_waitMaxUs = us;
            g_waitBucket[us < 100.0 ? 0 : us < 1000.0 ? 1 : us < 4000.0 ? 2 : us < 16000.0 ? 3 : 4]++;
        }
        g_consumed++;
    }
    if (g_workFailed && g_async) {
        g_async = 0;
        wglMakeCurrent(g_wDc, g_wRc);
        g_owner = OWN_GAME;
        u9log_line("GLQ render thread could not make the context current (err=%ld) - playing on the game thread again",
                   (long)(g_workFailed & 0xFFFF));
    }
}

static void submit(unsigned char *buf, unsigned len, int swap, int release)
{
    wait_idle();
    if (!g_async) {
        if (len) replay_buf(buf, len);
        if (swap) SwapBuffers(g_wDc);
        return;
    }
    g_job.buf = buf; g_job.len = len; g_job.swap = swap; g_job.release = release;
    { LARGE_INTEGER k; QueryPerformanceCounter(&k); g_job.kick = k.QuadPart; }
    g_kicked++;
    SetEvent(g_evWork);
}

void u9q_wait_idle(void) { wait_idle(); }
int  u9q_recording(void) { return g_recOn; }

static void flip_buffers(void)
{
    g_bufCur ^= 1;
    g_rec = g_bufs[g_bufCur];
    g_recLen = 0;
}

static void q_overflow(void)
{
    if (g_async && g_owner == OWN_WORKER) {
        static unsigned shown;
        g_nOverflow++;
        if (shown++ < 12)
            u9log_line("GLQ overflow: buffer %u bytes used of %u, frame %u", g_recLen, (unsigned)REC_BYTES, u9log_frame());
        submit(g_rec, g_recLen, 0, 0);
        flip_buffers();
    } else {
        u9q_flush();
    }
}

static void take_back(void)
{
    submit(g_rec, g_recLen, 0, 1);
    g_recLen = 0;
    wait_idle();
    if (!g_async) return;
    wglMakeCurrent(g_wDc, g_wRc);
    g_owner = OWN_GAME;
    g_nTakeBack++;
}

HGLRC u9q_current_context(void)
{
    return g_async && g_owner == OWN_WORKER ? g_wRc : wglGetCurrentContext();
}
HDC u9q_current_dc(void)
{
    return g_async && g_owner == OWN_WORKER ? g_wDc : wglGetCurrentDC();
}
int  u9q_async(void) { return g_async; }

static void render_thread_stop(void)
{
    if (!g_wThread) return;
    if (g_async && g_owner == OWN_WORKER) take_back();
    g_async = 0;
    InterlockedExchange(&g_wQuit, 1);
    SetEvent(g_evWork);
    WaitForSingleObject(g_wThread, 1000);
    CloseHandle(g_wThread);
    g_wThread = NULL;
    u9log_line("GLQ render thread stopped");
}

int u9q_have_context(void)
{
    return g_async ? 1 : (wglGetCurrentContext() != NULL);
}

void u9q_acquire(void)
{
    if (g_async && g_owner == OWN_WORKER) take_back();
}

void u9q_flush(void)
{
    unsigned len;
    if (g_async && g_owner == OWN_WORKER) take_back();
    if (!g_recLen) return;
    len = g_recLen;
    g_recLen = 0;
    replay_buf(g_rec, len);
}

typedef struct {
    unsigned char call[5];
    unsigned char jmp[6];
    unsigned char pad[1];
    void         *real;
} Thunk;

static const char *const g_coreNames[] = {
    "AlphaFunc",
    "Begin",
    "BindTexture",
    "BlendFunc",
    "CallLists",
    "Clear",
    "ClearColor",
    "ClearDepth",
    "Color3f",
    "Color4f",
    "ColorMask",
    "ColorPointer",
    "DeleteLists",
    "DeleteTextures",
    "DepthFunc",
    "DepthMask",
    "Disable",
    "DisableClientState",
    "DrawArrays",
    "DrawBuffer",
    "DrawElements",
    "Enable",
    "EnableClientState",
    "End",
    "Fogf",
    "Fogfv",
    "Fogi",
    "FrontFace",
    "GenLists",
    "GenTextures",
    "GetError",
    "GetFloatv",
    "GetIntegerv",
    "GetString",
    "GetTexImage",
    "GetTexLevelParameteriv",
    "Hint",
    "IsEnabled",
    "LineWidth",
    "ListBase",
    "LoadIdentity",
    "MatrixMode",
    "Ortho",
    "PixelStorei",
    "PolygonMode",
    "PopAttrib",
    "PopClientAttrib",
    "PopMatrix",
    "PushAttrib",
    "PushClientAttrib",
    "PushMatrix",
    "RasterPos2f",
    "ReadBuffer",
    "ReadPixels",
    "Scissor",
    "ShadeModel",
    "TexCoord2f",
    "TexCoordPointer",
    "TexEnvi",
    "TexImage2D",
    "TexParameterf",
    "TexParameterfv",
    "TexParameteri",
    "TexSubImage2D",
    "Vertex2f",
    "VertexPointer",
    "Viewport",
};

#define MAX_THUNKS 512
static const char *g_thunkName[MAX_THUNKS];
static Thunk *g_thunkAddr[MAX_THUNKS];
static unsigned g_thunkTotal;

typedef struct { const char *what; unsigned arg; uintptr_t site; unsigned long n; } SiteHit;
#define MAX_SITES 512
static SiteHit g_site[MAX_SITES];
static unsigned g_siteN;
static unsigned long g_nSyncEmpty, g_nSyncLost;

static void note_forced(const char *what, unsigned arg, uintptr_t site)
{
    unsigned j;
    if (!g_recLen) { g_nSyncEmpty++; return; }
    g_nSync++;
    U9B_COUNT(U9B_GLQ_FORCED, 1);
    for (j = 0; j < g_siteN; j++)
        if (g_site[j].site == site && g_site[j].arg == arg && g_site[j].what == what) { g_site[j].n++; return; }
    if (g_siteN < MAX_SITES) {
        g_site[g_siteN].what = what; g_site[g_siteN].arg = arg;
        g_site[g_siteN].site = site; g_site[g_siteN].n = 1; g_siteN++;
    } else {
        g_nSyncLost++;
    }
}

static void __attribute__((noinline, optimize("no-omit-frame-pointer"))) flush_counted(void)
{
    void *ret = __builtin_return_address(0);
    void **fp = (void **)__builtin_frame_address(0);
    uintptr_t caller = fp ? (uintptr_t)fp[2] : 0;
    unsigned i;
    for (i = 0; i < g_thunkTotal; i++)
        if ((unsigned char *)ret == g_thunkAddr[i]->call + 5) break;
    note_forced(i < g_thunkTotal ? g_thunkName[i] : "?", 0, caller);
    u9q_flush();
}

static Thunk *g_thunks;
static unsigned g_thunkN, g_thunkCap;

static void *make_thunk_n(void *real, const char *name)
{
    Thunk *t;
    unsigned i;
    if (!real) return NULL;
    for (i = 0; i < g_thunkTotal; i++)
        if (g_thunkAddr[i]->real == real) return g_thunkAddr[i];
    for (i = 0; i < g_thunkN; i++)
        if (g_thunks[i].real == real) return &g_thunks[i];
    if (g_thunkN == g_thunkCap) {
        g_thunks = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        g_thunkCap = g_thunks ? 4096 / sizeof(Thunk) : 0;
        g_thunkN = 0;
        if (!g_thunks) return real;
    }
    t = &g_thunks[g_thunkN++];
    if (g_thunkTotal < MAX_THUNKS) {
        g_thunkAddr[g_thunkTotal] = t;
        g_thunkName[g_thunkTotal] = name;
        g_thunkTotal++;
    }
    t->call[0] = 0xE8;
    *(int32_t *)(t->call + 1) = (int32_t)((uintptr_t)flush_counted - (uintptr_t)(t->call + 5));
    t->jmp[0] = 0xFF;
    t->jmp[1] = 0x25;
    *(void ***)(t->jmp + 2) = &t->real;
    t->pad[0] = 0x90;
    t->real = real;
    return t;
}

void *u9q_wrap_proc(void *real, const char *name)
{
    if (!g_recOn || !real) return real;
    if (!strcmp(name, "glBindFramebuffer")) { g_real_X_BindFramebuffer = (F_X_BindFramebuffer)real; return (void *)hook_BindFramebuffer; }
#define EXMATCH(N,s) if (!strcmp(name, s)) { g_real_X_##N = (F_X_##N)real; return (void *)rec_X_##N; }
#define EX1(N,s,a) EXMATCH(N,s)
#define EX2(N,s,a,b) EXMATCH(N,s)
#define EX3(N,s,a,b,c) EXMATCH(N,s)
#define EX4(N,s,a,b,c,d) EXMATCH(N,s)
#define EX5(N,s,a,b,c,d,e) EXMATCH(N,s)
#include "glext.def"
#undef EX1
#undef EX2
#undef EX3
#undef EX4
#undef EX5
    if (!strcmp(name, "glDrawBuffers")) { g_realDrawBuffers = (DrawBuffersFn)real; return (void *)hook_DrawBuffers; }
    if (!strcmp(name, "glUniform1fv")) { g_realUniformV[1] = (UniformVFn)real; return (void *)hook_Uniform1fv; }
    if (!strcmp(name, "glUniform2fv")) { g_realUniformV[2] = (UniformVFn)real; return (void *)hook_Uniform2fv; }
    if (!strcmp(name, "glUniform3fv")) { g_realUniformV[3] = (UniformVFn)real; return (void *)hook_Uniform3fv; }
    if (!strcmp(name, "glUniform4fv")) { g_realUniformV[4] = (UniformVFn)real; return (void *)hook_Uniform4fv; }
    if (!strcmp(name, "glFogCoordPointer") || !strcmp(name, "glFogCoordPointerEXT")) {
        g_realFogPtr = (FogPtrFn)real;
        return (void *)hook_FogCoordPointer;
    }
    return make_thunk_n(real, name);
}

void u9q_record_install(void)
{
    static int tried;
    unsigned i;
    void **api;
    if (tried) return;
    tried = 1;
    if (!u9cfg_int("gl_record", 1)) return;
    g_rec = malloc(REC_BYTES);
    if (!g_rec) return;
    g_recOn = 1;
    if (u9cfg_int("gl_render_thread", 1) && !u9cfg_int("hold_context", 1))
        u9log_line("GLQ gl_render_thread = 1 needs hold_context = 1 - playing on the game thread");
    else if (u9cfg_int("gl_render_thread", 1)) {
        g_bufs[0] = g_rec;
        g_bufs[1] = malloc(REC_BYTES);
        g_wDc = u9gl_device_context();
        g_wRc = u9gl_render_context();
        QueryPerformanceFrequency(&g_qpf);
        g_evWork = CreateEventA(NULL, FALSE, FALSE, NULL);
        g_evDone = CreateEventA(NULL, FALSE, FALSE, NULL);
        if (g_bufs[1] && g_wDc && g_wRc && g_evWork && g_evDone)
            g_wThread = CreateThread(NULL, 0, render_worker, NULL, 0, NULL);
        if (g_wThread) {
            g_async = 1;
            u9life_push("GL render thread", render_thread_stop);
            u9log_line("GLQ render thread on: the second thread owns the context and plays each frame");
        } else {
            u9log_line("GLQ render thread could not start - playing on the game thread");
        }
    }

    api = (void **)&u9gl_api;
    for (i = 0; i < sizeof(U9GlApi) / sizeof(void *); i++)
        api[i] = make_thunk_n(((void **)&u9gl_real)[i],
                              i < sizeof g_coreNames / sizeof *g_coreNames ? g_coreNames[i] : "?");

#define R0(N) u9gl_api.N = rec_##N;
#define R1(N,a) u9gl_api.N = rec_##N;
#define R2(N,a,b) u9gl_api.N = rec_##N;
#define R3(N,a,b,c) u9gl_api.N = rec_##N;
#define R4(N,a,b,c,d) u9gl_api.N = rec_##N;
#define R5(N,a,b,c,d,e) u9gl_api.N = rec_##N;
#define R6(N,a,b,c,d,e,f) u9gl_api.N = rec_##N;
#include "glcalls.def"
#undef R0
#undef R1
#undef R2
#undef R3
#undef R4
#undef R5
#undef R6
    u9gl_api.VertexPointer = hook_VertexPointer;
    u9gl_api.ColorPointer = hook_ColorPointer;
    u9gl_api.TexCoordPointer = hook_TexCoordPointer;
    u9gl_api.EnableClientState = hook_EnableClientState;
    u9gl_api.DisableClientState = hook_DisableClientState;
    u9gl_api.PushClientAttrib = hook_PushClientAttrib;
    u9gl_api.PopClientAttrib = hook_PopClientAttrib;
    u9gl_api.DrawArrays = hook_DrawArrays;
    u9gl_api.DrawElements = hook_DrawElements;
    u9gl_api.CallLists = hook_CallLists;
    u9gl_api.TexSubImage2D = hook_TexSubImage2D;
    u9gl_api.Fogfv = hook_Fogfv;
    u9gl_api.TexParameterfv = hook_TexParameterfv;
    u9gl_api.PixelStorei = hook_PixelStorei;
    track_init();
    {
        GLuint probe[8], top = 0;
        int k;
        u9gl_real.GenTextures(8, probe);
        for (k = 0; k < 8; k++) if (probe[k] > top) top = probe[k];
        g_nextTex = top + 4096;
        u9gl_real.DeleteTextures(8, probe);
        u9gl_api.GenTextures = hook_GenTextures;
        u9gl_api.DeleteTextures = hook_DeleteTextures;
    }
    u9gl_api.ClearColor = hook_ClearColor;
    u9gl_api.Scissor = hook_Scissor;
    u9gl_api.Enable = hook_Enable;
    u9gl_api.Disable = hook_Disable;
    u9gl_api.DepthFunc = hook_DepthFunc;
    u9gl_api.DrawBuffer = hook_DrawBuffer;
    u9gl_api.PushAttrib = hook_PushAttrib;
    u9gl_api.PopAttrib = hook_PopAttrib;
    u9gl_api.GetIntegerv = hook_GetIntegerv;
    u9gl_api.GetFloatv = hook_GetFloatv;
    u9gl_api.IsEnabled = hook_IsEnabled;
    g_arr[ARR_VERTEX].on   = u9gl_real.IsEnabled(0x8074) ? 1 : 0;
    g_arr[ARR_COLOR].on    = u9gl_real.IsEnabled(0x8076) ? 1 : 0;
    g_arr[ARR_TEXCOORD].on = u9gl_real.IsEnabled(0x8078) ? 1 : 0;
    {
        GLint v = 4;
        u9gl_real.GetIntegerv(0x0CF5, &v);
        g_unpackAlign = v;
        v = 0; u9gl_real.GetIntegerv(0x0CF2, &v); g_unpackRow = v;
        v = 0; u9gl_real.GetIntegerv(0x0CF3, &v); g_unpackBad = v != 0;
        v = 0; u9gl_real.GetIntegerv(0x0CF4, &v); if (v) g_unpackBad = 1;
    }
    u9log_line("GLQ recorder on: %d call kinds are queued, the rest play the queue first; "
               "played on %s%s", (int)OP_COUNT, g_async ? "the render thread" : "the game thread",
               g_verify ? "; verify on" : "");
}

int u9q_record_frame_end(unsigned frame, int present)
{
    int swapped = 0;
    if (g_async) {
        if (g_owner == OWN_GAME) {
            wglMakeCurrent(NULL, NULL);
            g_owner = OWN_WORKER;
        }
        submit(g_rec, g_recLen, present, 0);
        flip_buffers();
        if (g_async) { swapped = 1; if (present) g_nSwaps++; }
    } else {
        u9q_flush();
    }
    if (g_recOn && frame && (frame % 300) == 0) {
        if (g_verify) u9log_line("GLQ VERIFY: %u differing answers so far", g_verifyBad);
        u9log_line("GLQ per frame (300 frames): %.0f calls recorded, %.2f plays, of which %.2f forced "
                   "by a call needing the driver; %.1f more such calls found nothing to play",
                   g_nRec / 300.0, g_nFlush / 300.0, g_nSync / 300.0, g_nSyncEmpty / 300.0);
        u9log_line("GLQ bytes per frame: %.0f KB all, %.0f KB vertex arrays, %.0f KB texture uploads in %.1f calls",
                   g_nBytes / 300.0 / 1024.0, g_nArrBytes / 300.0 / 1024.0,
                   g_nTexBytes / 300.0 / 1024.0, g_nTexCalls / 300.0);
        if (g_wThread) {
            u9log_line("GLQ render thread: worker busy %.2f ms/frame, game waited %.2f ms/frame, "
                       "%lu context take-backs, %lu swaps, %lu buffer overflows",
                       g_workBusyUs / 300.0 / 1000.0, g_waitUs / 300.0 / 1000.0, g_nTakeBack, g_nSwaps, g_nOverflow);
            u9log_line("GLQ waits: <0.1ms %lu, <1ms %lu, <4ms %lu, <16ms %lu, longer %lu, longest %.1f ms; "
                       "worker start latency %.0f us, longest job %.1f ms",
                       g_waitBucket[0], g_waitBucket[1], g_waitBucket[2], g_waitBucket[3], g_waitBucket[4],
                       g_waitMaxUs / 1000.0, g_nJobs ? g_startLatUs / (double)g_nJobs : 0.0, g_jobMaxUs / 1000.0);
        } else if (g_nOverflow) {
            u9log_line("GLQ buffer overflows: %lu", g_nOverflow);
        }
        g_nOverflow = 0;
        memset(g_waitBucket, 0, sizeof g_waitBucket);
        g_startLatUs = g_jobMaxUs = g_waitMaxUs = 0.0;
        g_nJobs = 0;
        g_workBusyUs = g_waitUs = 0.0;
        g_nTakeBack = g_nSwaps = 0;
        u9log_line("GLQ DrawElements recorded per frame: %.1f calls, %.0f KB gathered",
                   g_nElemRec / 300.0, g_nElemBytes / 300.0 / 1024.0);
        g_nElemRec = 0; g_nElemBytes = 0;
        g_nBytes = g_nArrBytes = g_nTexBytes = g_nTexCalls = 0;
        {
            unsigned k, j, m, best;
            unsigned long sum[MAX_SITES];
            char line[600];
            int  len = 0;
            uintptr_t base = (uintptr_t)GetModuleHandleA("u9log.dll");
            line[0] = 0;
            for (j = 0; j < g_siteN; j++) {
                sum[j] = 0;
                for (m = 0; m < g_siteN; m++)
                    if (g_site[m].what == g_site[j].what) {
                        if (m < j) break;
                        sum[j] += g_site[m].n;
                    }
                if (m < j) sum[j] = 0;
            }
            for (k = 0; k < 14; k++) {
                best = (unsigned)-1;
                for (j = 0; j < g_siteN; j++)
                    if (sum[j] && (best == (unsigned)-1 || sum[j] > sum[best])) best = j;
                if (best == (unsigned)-1) break;
                if (len < (int)sizeof line - 1)
                    len += snprintf(line + len, sizeof line - len, " %s %lu (%.2f);",
                                    g_site[best].what, sum[best], sum[best] / 300.0);
                sum[best] = 0;
            }
            u9log_line("GLQ forced plays by call, total over 300 frames (per frame):%s%s",
                       line[0] ? line : " none", g_nSyncLost ? " [site table full; some uncounted]" : "");
            for (k = 0; k < 12; k++) {
                unsigned bj = (unsigned)-1;
                for (j = 0; j < g_siteN; j++)
                    if (g_site[j].n && (bj == (unsigned)-1 || g_site[j].n > g_site[bj].n)) bj = j;
                if (bj == (unsigned)-1) break;
                if (g_site[bj].arg)
                    u9log_line("GLQ forced at u9log.dll+0x%lX by %s 0x%04X: %lu (%.2f per frame)",
                               (unsigned long)(g_site[bj].site - base), g_site[bj].what, g_site[bj].arg,
                               g_site[bj].n, g_site[bj].n / 300.0);
                else
                    u9log_line("GLQ forced at u9log.dll+0x%lX by %s: %lu (%.2f per frame)",
                               (unsigned long)(g_site[bj].site - base), g_site[bj].what,
                               g_site[bj].n, g_site[bj].n / 300.0);
                g_site[bj].n = 0;
            }
            g_siteN = 0;
            g_nSyncEmpty = g_nSyncLost = 0;
        }
        g_nRec = g_nFlush = g_nSync = 0;
    }
    return swapped;
}
