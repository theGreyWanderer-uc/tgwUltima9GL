#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../common/patchmgr.h"
#include "../common/symbols.h"
#include "../common/lifecycle.h"
#include "../injection/config.h"
#include "../fix/lightwatch.h"
#include "glmousemap.h"
#include "bench.h"

void u9log_line(const char *fmt, ...);
int  u9gl_picture_screen_rect(RECT *out);

#define APP_OBJECT     0x00850228u
#define APP_HWND       0x04u
#define APP_CAMERA     0xBCu
#define CAM_SCALED     0x108u
#define CAM_SCALE_X    0x10Cu
#define CAM_SCALE_Y    0x110u

typedef BOOL (WINAPI *SetCursorPosFn)(int, int);

static int            g_enabled;
static SetCursorPosFn o_setCursor;
static HHOOK          g_hook;
static int            g_hookState;

static int   g_active;
static HWND  g_game;
static POINT g_gameOrigin;
static RECT  g_pic;
static float g_readX, g_readY;
static float g_writeX, g_writeY;

static unsigned g_msgsMapped, g_setsMapped, g_setsPassed;

static const uintptr_t GRID_CALLERS[] = {
    0x00497493u,
    0x00498FF8u, 0x0049928Eu, 0x004993F3u, 0x0049958Du, 0x00499744u
};

int u9_readable(uintptr_t p, unsigned n);
static int read_ok(uintptr_t p, unsigned n) { return p && u9_readable(p, n); }

static uint32_t rd(uintptr_t p) { return read_ok(p, 4) ? *(const volatile uint32_t *)p : 0; }

static float rdf(uintptr_t p)
{
    float f = 0.0f;
    if (read_ok(p, 4)) memcpy(&f, (const void *)p, 4);
    return f;
}

static int is_grid_caller(uintptr_t ra)
{
    unsigned i;
    for (i = 0; i < sizeof GRID_CALLERS / sizeof GRID_CALLERS[0]; i++)
        if (GRID_CALLERS[i] == ra) return 1;
    return 0;
}

static int iround(float f) { return f < 0.0f ? (int)(f - 0.5f) : (int)(f + 0.5f); }

static int g_lastHit;
static int g_drag;

int u9gl_mousemap_last_hit(void) { return g_lastHit; }
int u9gl_mousemap_dragging(void) { return g_drag; }

static int   g_engPtOk;
static float g_engPtX, g_engPtY;

int u9gl_mousemap_engine_point(float *x, float *y)
{
    if (!g_active || !g_engPtOk) return 0;
    *x = g_engPtX; *y = g_engPtY;
    return 1;
}

#define UI_DIAG_MAX 30000u
static int      g_diagUi;
static unsigned g_diagLines;

int  u9gl_ui_diag_on(void) { return g_diagUi && g_diagLines < UI_DIAG_MAX; }
void u9gl_ui_diag_count(void)
{
    if (++g_diagLines == UI_DIAG_MAX)
        u9log_line("UIMOUSE line cap (%u) reached - no more UIMOUSE lines this session", UI_DIAG_MAX);
}

int u9gl_mousemap_pointer(float *x, float *y)
{
    POINT p;
    int pw = g_pic.right - g_pic.left, ph = g_pic.bottom - g_pic.top;
    if (!g_active || pw < 1 || ph < 1 || !GetCursorPos(&p)) return 0;
    *x = (float)(p.x - g_pic.left) * 640.0f / (float)pw * g_writeX;
    *y = (float)(p.y - g_pic.top) * 480.0f / (float)ph * g_writeY;
    return 1;
}

#define UI_MANAGER      0x013259C4u
#define UIM_ROOTS       0x3Cu
#define UIM_CURRENT     0x60u
#define VTBL_GAMEUI     0x00745B18u
#define W_KIND          0x0Cu
#define W_PARENT        0x24u
#define W_RECT          0x2Cu
#define KIND_ITEM_ICON  0x0Du

#define U9THISCALL __attribute__((thiscall))
typedef struct { uint32_t type; int32_t x, y; uint32_t rest[5]; } UiEvent;
typedef void *(U9THISCALL *HitTestFn)(void *widget, UiEvent ev, void *exclude, uint32_t excludeKind);
typedef char ui_event_is_32_bytes[sizeof(UiEvent) == 32 ? 1 : -1];

static HitTestFn g_hitTest;

#define EV_FLAGS        0x14u
#define EV_MARK         0x40000000u
#define EV_ONLY_SHIFT   24
#define EV_ONLY_MASK    0x0F000000u
#define VTBL_CONTAINER  0x00753448u
#define VTBL_BACKPACK   0x007534F0u
#define UIM_EVENT       0x14u

typedef int (U9THISCALL *ContainsFn)(void *widget, void *event);
typedef int (U9THISCALL *OneArgFn)(void *self);

static ContainsFn o_contains;
static OneArgFn   o_heldKeys, o_popA, o_popB;
static int        g_hideReady;
static int        g_markEvent;
static int        g_hideWidgets;
static uintptr_t  g_only[16];
static uintptr_t  g_markOnly;
static uintptr_t  g_onlyWidget;

static unsigned only_number(uintptr_t w)
{
    static unsigned next;
    unsigned i;
    for (i = 1; i < 16; i++) if (g_only[i] == w) return i;
    next = next % 15u + 1u;
    g_only[next] = w;
    return next;
}

static int only_allows(uintptr_t widget, uintptr_t only)
{
    uintptr_t p;
    int i;
    uint32_t v = *(const volatile uint32_t *)widget;
    if (v == VTBL_GAMEUI) return 1;
    if (only == U9UI_NO_WINDOWS) return v != VTBL_CONTAINER && v != VTBL_BACKPACK;
    for (p = widget, i = 0; p && i < 8; p = rd(p + W_PARENT), i++) if (p == only) return 1;
    for (p = only, i = 0; p && i < 8; p = rd(p + W_PARENT), i++) if (p == widget) return 1;
    return 0;
}
static int32_t    g_evX, g_evY;

void u9gl_mousemap_event_point(float *x, float *y) { *x = (float)g_evX; *y = (float)g_evY; }

static unsigned   g_marked;

static int U9THISCALL h_contains(void *widget, void *event)
{
    if (g_hideWidgets && *(const volatile uint32_t *)widget != VTBL_GAMEUI) return 0;
    if (g_onlyWidget && !only_allows((uintptr_t)widget, g_onlyWidget)) return 0;
    return o_contains(widget, event);
}

static int U9THISCALL h_heldKeys(void *event)
{
    int r = o_heldKeys(event);
    if (g_hideReady && g_active && g_markEvent) {
        *(volatile uint32_t *)((uintptr_t)event + EV_FLAGS) |= EV_MARK;
        g_marked++;
    } else if (g_hideReady && g_active && g_markOnly) {
        *(volatile uint32_t *)((uintptr_t)event + EV_FLAGS) |= only_number(g_markOnly) << EV_ONLY_SHIFT;
    }
    return r;
}

static int popped(void *mgr, int r)
{
    if (r & 0xFF) {
        uintptr_t ev = *(const volatile uintptr_t *)((uintptr_t)mgr + UIM_EVENT);
        volatile uint32_t *flags = (volatile uint32_t *)(ev + EV_FLAGS);
        g_evX = *(const volatile int32_t *)(ev + 4u);
        g_evY = *(const volatile int32_t *)(ev + 8u);
        g_hideWidgets = (*flags & EV_MARK) != 0;
        g_onlyWidget = g_only[(*flags & EV_ONLY_MASK) >> EV_ONLY_SHIFT];
        *flags &= ~(EV_MARK | EV_ONLY_MASK);
    }
    return r;
}

static int U9THISCALL h_popA(void *mgr) { return popped(mgr, o_popA(mgr)); }
static int U9THISCALL h_popB(void *mgr) { return popped(mgr, o_popB(mgr)); }

#define APP_CAMMGR      0xC0u
#define APP_RETICLE     0xC8u
#define RETICLE_MODE    0x08u
#define CM_CAMERA       0x10u
#define CM_RAY          0xDCu
#define CAM_FOCAL_X     0x08u
#define CAM_FOCAL_Y     0x0Cu
#define CAM_CENTRE_X    0xA4u
#define CAM_CENTRE_Y    0xA8u
#define CAM_YAW         0x140u
#define CAM_PITCH       0x144u
#define AIM_POINTER     0x0083D3B8u

typedef int  (U9THISCALL *DropInWorldFn)(void *icon, void *event);
typedef void (U9THISCALL *FromEulerFn)(float *quat, float pitch, float mid, float yaw);
typedef void (U9THISCALL *ToMatrixFn)(float *quat, float *m);

static DropInWorldFn o_dropInWorld;
static FromEulerFn   g_fromEuler;
static ToMatrixFn    g_toMatrix;
static unsigned      g_reaimed;

static void reaim(void)
{
    uintptr_t app = rd(APP_OBJECT), mgr, cam, ret;
    float q[4] = { 1, 0, 0, 0 };
    float m[12] = { 1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0 };
    float fx, fy, v[3], r[3], len, *ray;
    int i;

    if (!g_active || !app) return;
    mgr = rd(app + APP_CAMMGR);
    ret = rd(app + APP_RETICLE);
    cam = mgr ? rd(mgr + CM_CAMERA) : 0;
    if (!cam || !ret || rd(ret + RETICLE_MODE) != 1u || !read_ok(mgr + CM_RAY, 12)) return;
    fx = rdf(cam + CAM_FOCAL_X);
    fy = rdf(cam + CAM_FOCAL_Y);
    if (fx == 0.0f || fy == 0.0f) return;

    v[0] = ((float)(int)((float)g_evX * rdf(cam + CAM_SCALE_X) + 0.5f) - rdf(cam + CAM_CENTRE_X)) / fx;
    v[1] = 1.0f;
    v[2] = (rdf(cam + CAM_CENTRE_Y) - (float)(int)((float)g_evY * rdf(cam + CAM_SCALE_Y) + 0.5f)) / fy;
    g_fromEuler(q, rdf(cam + CAM_PITCH), 0.0f, rdf(cam + CAM_YAW));
    g_toMatrix(q, m);
    for (i = 0; i < 3; i++)
        r[i] = m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2] + m[i * 4 + 3];
    len = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (!(len > 1e-6f)) return;
    ray = (float *)(mgr + CM_RAY);
    if (g_diagUi)
        u9log_line("UIMOUSE an item leaves the interface at grid %d,%d (the pointer before: %d,%d):"
                   " ray %.3f,%.3f,%.3f -> %.3f,%.3f,%.3f", (int)g_evX, (int)g_evY,
                   (int)rd(AIM_POINTER), (int)rd(AIM_POINTER + 4u),
                   (double)ray[0], (double)ray[1], (double)ray[2],
                   (double)(r[0] / len), (double)(r[1] / len), (double)(r[2] / len));
    for (i = 0; i < 3; i++) ray[i] = r[i] / len;
    g_reaimed++;
}

static int U9THISCALL h_dropInWorld(void *icon, void *event)
{
    reaim();
    return o_dropInWorld(icon, event);
}

static void reaim_install(void)
{
    static const uint8_t expDrop[5]  = { 0xE8, 0x5B, 0x0C, 0x00, 0x00 };
    static const uint8_t expEuler[6] = { 0x81, 0xEC, 0xF8, 0x00, 0x00, 0x00 };
    static const uint8_t expMat[7]   = { 0x8B, 0x44, 0x24, 0x04, 0x50, 0xE8, 0x96 };
    static const U9PatchSpec drop = { "UI_REAIM", U9PATCH_CALLSITE,
        U9SYM_ICON_DROP_IN_WORLD_CALL, 5, expDrop, 5, U9PF_EXCLUSIVE };
    uintptr_t e = u9sym(U9SYM_ROT_FROM_EULER), t = u9sym(U9SYM_ROTATION_TO_MATRIX);

    if (g_hideReady && e && t &&
        read_ok(e, sizeof expEuler) && !memcmp((const void *)e, expEuler, sizeof expEuler) &&
        read_ok(t, sizeof expMat) && !memcmp((const void *)t, expMat, sizeof expMat)) {
        g_fromEuler = (FromEulerFn)e;
        g_toMatrix  = (ToMatrixFn)t;
        o_dropInWorld = (DropInWorldFn)u9patch_install(&drop, (void *)h_dropInWorld);
    }
    u9log_line("MOUSEMAP %s", o_dropInWorld
               ? "an item leaving the interface is aimed afresh"
               : "an item leaving the interface is NOT aimed afresh: it may show to the side for a frame");
}

#define LAYERS_LIST_A   0x04u
#define LAYERS_LIST_B   0x10u
#define LAYER_NEXT      0x04u
#define LAYER_BITMAP    0x08u
#define LAYER_TILES     0x10u
#define LAYER_X         0x18u
#define LAYER_Y         0x20u
#define LAYER_TEX       0x4F8u
#define LAYER_FLAGS     0x510u
#define LAYER_SIZE      0x51Cu
#define BITMAP_W        0x14u
#define BITMAP_H        0x18u
#define W_FIRST_CHILD   0x1Cu
#define W_NEXT          0x04u
#define W_BITMAP        0x60u

static uintptr_t game_root(void)
{
    uintptr_t mgr = rd(UI_MANAGER), roots, root;
    int32_t cur;
    if (!mgr) return 0;
    cur   = (int32_t)rd(mgr + UIM_CURRENT);
    roots = rd(mgr + UIM_ROOTS);
    if (!roots || cur < 0 || cur > 64) return 0;
    root = rd(roots + (uintptr_t)cur * 4u);
    return root && rd(root) == VTBL_GAMEUI ? root : 0;
}

#define AT(p, o) (*(const volatile uint32_t *)((p) + (o)))
static int ui_layers(U9UiLayer *out, int max)
{
    struct { uintptr_t widget, bitmap; } kid[96];
    int kids = 0;
    uintptr_t at = u9sym(U9SYM_UI_LAYERS), lists = at ? rd(at) : 0, root, n, w;
    int which, k = 0, guard, t;
    if (!lists) return 0;
    root = game_root();
    for (w = root ? rd(root + W_FIRST_CHILD) : 0; w && kids < 96 && read_ok(w, W_BITMAP + 4u); w = AT(w, W_NEXT)) {
        kid[kids].widget = w;
        kid[kids++].bitmap = AT(w, W_BITMAP);
    }
    for (which = 0; which < 2; which++) {
        n = rd(lists + (which ? LAYERS_LIST_B : LAYERS_LIST_A));
        for (guard = 0; n && guard < 256 && k < max; guard++, n = AT(n, LAYER_NEXT)) {
            U9UiLayer *l = &out[k];
            uintptr_t bmp;
            uint32_t flags;
            if (!read_ok(n, LAYER_SIZE)) break;
            flags = AT(n, LAYER_FLAGS);
            bmp = AT(n, LAYER_BITMAP);
            if ((flags & 1u) || !read_ok(bmp, BITMAP_H + 4u)) continue;
            memset(l, 0, sizeof *l);
            l->tiles = (int)AT(n, LAYER_TILES);
            if (l->tiles <= 0 || l->tiles > 6) continue;
            for (t = 0; t < l->tiles; t++) l->tex[t] = (short)AT(n, LAYER_TEX + 4u * (uintptr_t)t);
            l->framed = (flags & 2u) != 0;
            l->x = *(const volatile float *)(n + LAYER_X);
            l->y = *(const volatile float *)(n + LAYER_Y);
            l->w = (float)((int)AT(bmp, BITMAP_W) - 1);
            l->h = (float)((int)AT(bmp, BITMAP_H) - 1);
            for (t = 0; t < kids; t++)
                if (kid[t].bitmap == bmp) {
                    uint32_t v;
                    w = kid[t].widget;
                    v = AT(w, 0);
                    l->widget = w;
                    l->what = v == VTBL_CONTAINER || v == VTBL_BACKPACK ? U9UI_WINDOW
                            : (AT(w, W_KIND) >> 16) == KIND_ITEM_ICON ? U9UI_ICON : U9UI_OTHER;
                    break;
                }
            k++;
        }
    }
    return k;
}

static double   g_layersMs, g_layersMsMax;
static unsigned g_layersN;

int u9gl_ui_layers(U9UiLayer *out, int max)
{
    LARGE_INTEGER f, a, b;
    double ms;
    int n;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    n = ui_layers(out, max);
    QueryPerformanceCounter(&b);
    ms = (double)(b.QuadPart - a.QuadPart) * 1000.0 / (double)f.QuadPart;
    g_layersMs += ms;
    if (ms > g_layersMsMax) g_layersMsMax = ms;
    g_layersN++;
    return n;
}

static void hide_install(void)
{
    static const uint8_t expContains[7] = { 0x8B, 0x44, 0x24, 0x04, 0x83, 0xC1, 0x2C };
    static const uint8_t expKeys[5] = { 0xE8, 0x25, 0xFC, 0xFF, 0xFF };
    static const uint8_t expPopA[5] = { 0xE8, 0x74, 0x00, 0x00, 0x00 };
    static const uint8_t expPopB[5] = { 0xE8, 0x11, 0x00, 0x00, 0x00 };
    static const U9PatchSpec contains = { "UI_HIDE_CONTAINS", U9PATCH_INLINE,
        U9SYM_WIDGET_CONTAINS, 7, expContains, 7, U9PF_EXCLUSIVE };
    static const U9PatchSpec keys = { "UI_HIDE_MARK", U9PATCH_CALLSITE,
        U9SYM_INPUT_HELD_KEYS_CALL, 5, expKeys, 5, U9PF_EXCLUSIVE };
    static const U9PatchSpec popA = { "UI_HIDE_POP_A", U9PATCH_CALLSITE,
        U9SYM_INPUT_POP_CALL_A, 5, expPopA, 5, U9PF_EXCLUSIVE };
    static const U9PatchSpec popB = { "UI_HIDE_POP_B", U9PATCH_CALLSITE,
        U9SYM_INPUT_POP_CALL_B, 5, expPopB, 5, U9PF_EXCLUSIVE };

    if (g_hitTest &&
        (o_popA = (OneArgFn)u9patch_install(&popA, (void *)h_popA)) != NULL &&
        (o_popB = (OneArgFn)u9patch_install(&popB, (void *)h_popB)) != NULL &&
        (o_contains = (ContainsFn)u9patch_install(&contains, (void *)h_contains)) != NULL &&
        (o_heldKeys = (OneArgFn)u9patch_install(&keys, (void *)h_heldKeys)) != NULL)
        g_hideReady = 1;
    u9log_line("MOUSEMAP %s", g_hideReady
               ? "world points stay under the pointer: the game's stretched widgets are hidden for them"
               : "the game's widgets CANNOT be hidden (see the manifest): world points are moved off them");
}

static void hittest_resolve(void)
{
    static const uint8_t expect[7] = { 0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x30 };
    uintptr_t at = u9sym(U9SYM_WIDGET_HITTEST);
    if (at && read_ok(at, sizeof expect) && !memcmp((const void *)at, expect, sizeof expect))
        g_hitTest = (HitTestFn)at;
    u9log_line("MOUSEMAP the game's own hit test %s", g_hitTest ? "found: it decides what is"
               " interface and what is world" : "NOT found: the interface's pictures decide");
}

static int game_widget(float gx, float gy, uintptr_t only, uintptr_t *widget, int r[4])
{
    uintptr_t onlyBefore = g_onlyWidget;
    uintptr_t root, w, p;
    int       depth;
    UiEvent   ev;

    *widget = 0;
    if (!g_hitTest) return -1;
    root = game_root();
    if (!root) return -1;
    depth = g_hideWidgets;
    g_hideWidgets = 0;
    g_onlyWidget = g_hideReady ? only : 0;

    memset(&ev, 0, sizeof ev);
    ev.type = 1;
    ev.x = (int32_t)gx;
    ev.y = (int32_t)gy;
    w = (uintptr_t)g_hitTest((void *)root, ev, (void *)root, KIND_ITEM_ICON);
    g_hideWidgets = depth;
    g_onlyWidget = onlyBefore;
    if (!w || w == root) return 0;

    *widget = w;
    memcpy(r, (const void *)(w + W_RECT), 4 * sizeof r[0]);
    for (p = rd(w + W_PARENT), depth = 0; p && depth < 16; p = rd(p + W_PARENT), depth++) {
        int dx = (int)rd(p + W_RECT), dy = (int)rd(p + W_RECT + 4u);
        r[0] += dx; r[2] += dx;
        r[1] += dy; r[3] += dy;
    }
    if (r[2] - r[0] >= 600 && r[3] - r[1] >= 440) return -1;
    return 1;
}

int u9gl_ui_game_hit(float gx, float gy, uintptr_t only)
{
    uintptr_t w;
    int r[4];
    return game_widget(gx, gy, only, &w, r);
}

static const char *msg_name(UINT msg)
{
    switch (msg) {
    case WM_MOUSEMOVE: return "move";
    case WM_LBUTTONDOWN: return "L-down";
    case WM_LBUTTONUP: return "L-up";
    case WM_LBUTTONDBLCLK: return "L-dbl";
    case WM_RBUTTONDOWN: return "R-down";
    case WM_RBUTTONUP: return "R-up";
    case WM_RBUTTONDBLCLK: return "R-dbl";
    case WM_MBUTTONDOWN: return "M-down";
    case WM_MBUTTONUP: return "M-up";
    default: return "other";
    }
}

static BOOL WINAPI h_setCursor(int x, int y)
{
    uintptr_t ra = (uintptr_t)__builtin_return_address(0);
    if (g_drag == 2 && g_active && is_grid_caller(ra)) {
        if (u9gl_ui_diag_on()) {
            u9gl_ui_diag_count();
            u9log_line("UIMOUSE frame %u put-back by 0x%08X to %d,%d SKIPPED (drag)",
                       u9gl_ui_frame(), (unsigned)(ra - 6u), x, y);
        }
        return TRUE;
    }
    if (g_active && is_grid_caller(ra)) {
        float gx = (float)(x - g_gameOrigin.x) / g_writeX;
        float gy = (float)(y - g_gameOrigin.y) / g_writeY;
        if (g_lastHit) {
            float ex = gx * g_writeX, ey = gy * g_writeY;
            if (u9gl_ui_fwd(&ex, &ey)) { gx = ex / g_writeX; gy = ey / g_writeY; }
        }
        int nx = g_pic.left + iround(gx * (float)(g_pic.right - g_pic.left) / 640.0f);
        int ny = g_pic.top  + iround(gy * (float)(g_pic.bottom - g_pic.top) / 480.0f);
        if (u9gl_ui_diag_on() && u9gl_ui_active()) {
            u9gl_ui_diag_count();
            u9log_line("UIMOUSE frame %u put-back by 0x%08X: engine grid %.1f,%.1f -> screen %d,%d"
                       " (through the interface %d)", u9gl_ui_frame(), (unsigned)(ra - 6u),
                       (double)((float)(x - g_gameOrigin.x) / g_writeX),
                       (double)((float)(y - g_gameOrigin.y) / g_writeY), nx, ny, g_lastHit);
        }
        if (++g_setsMapped <= 6)
            u9log_line("MOUSEMAP cursor put back by 0x%08X: %d,%d -> %d,%d (grid %.1f,%.1f)",
                       (unsigned)(ra - 6u), x, y, nx, ny, gx, gy);
        x = nx;
        y = ny;
    } else if (g_active) {
        g_setsPassed++;
    }
    return o_setCursor(x, y);
}

static unsigned g_bookMsgs, g_bookSaved;

static int book_takes(float gx, float gy)
{
    return u9light_book_open() && u9gl_ui_game_hit(gx, gy, 0) < 0;
}

static void ui_message(UINT msg, WPARAM keys, DWORD when, float *gx, float *gy)
{
    static float dx0, dy0, dpx, dpy, drx = 1.0f, dry = 1.0f, lastUx, lastUy;
    static float src[4];
    static int   srcWin;
    static uintptr_t srcW;
    static int   srcAt[2];
    static float srcPx, srcPy, srcUx, srcUy;
    int at[2] = { 0, 0 };
    float px = *gx * g_writeX, py = *gy * g_writeY;
    float ux = px, uy = py, gx0 = *gx, gy0 = *gy, brx = 1.0f, bry = 1.0f;
    float bookX = 0.0f;
    int under, hit, how, dragBefore = g_drag, press, held, behind = 0;

    g_markEvent = 0;
    g_markOnly = 0;
    press = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
    held  = msg != WM_LBUTTONUP && (keys & MK_LBUTTON);
    if (g_drag == 1 && srcWin && (held || msg == WM_LBUTTONUP) &&
        (srcW ? u9gl_ui_window_at(srcW, at) && (at[0] != srcAt[0] || at[1] != srcAt[1])
              : u9gl_ui_window_moved(src))) {
        g_drag = 2;
        dx0 = px; dy0 = py; dpx = lastUx; dpy = lastUy;
        if (srcW) { dx0 = srcPx; dy0 = srcPy; dpx = srcUx; dpy = srcUy; }
        if (u9gl_ui_diag_on()) {
            u9gl_ui_diag_count();
            u9log_line("UIMOUSE frame %u window move: its run left %.0f,%.0f - following the mouse"
                       " by distance from %.1f,%.1f", u9gl_ui_frame(), (double)src[0], (double)src[1],
                       (double)(dpx / g_writeX), (double)(dpy / g_writeY));
        }
    }
    under = u9gl_ui_unmap(&ux, &uy, &brx, &bry);
    if (g_drag != 2 && book_takes(*gx, *gy)) {
        g_bookMsgs++;
        if (under) { behind = under; bookX = ux / g_writeX; g_bookSaved++; }
        under = 0;
        ux = px; uy = py;
        hit = 0;
        how = 5;
    } else if (g_drag == 2 && (held || msg == WM_LBUTTONUP)) {
        float mx = px - dx0, my = py - dy0;
        if (!srcW || !u9gl_ui_drag(srcW, srcAt, &mx)) { mx *= drx; my *= dry; }
        ux = dpx + mx;
        uy = dpy + my;
        hit = 1;
        how = 1;
    } else if (under) {
        int hud = 0;
        float rr[4];
        hit = 1;
        how = 2;
        g_markOnly = u9gl_ui_box_window(under - 1, at);
        if (!g_markOnly && u9gl_ui_box_info(under - 1, rr, NULL, &hud) && hud) g_markOnly = U9UI_NO_WINDOWS;
    } else {
        ux = px; uy = py;
        if (g_hideReady && u9gl_ui_game_hit(*gx, *gy, 0) == 1) {
            g_markEvent = 1;
            hit = 0;
            how = 4;
        } else {
            hit = u9gl_ui_world_point(&ux, &uy);
            how = hit ? 3 : 0;
        }
    }
    if (press) {
        float r[4], o[4];
        int hud = 1;
        g_drag = 1;
        srcWin = under && u9gl_ui_box_info(under - 1, r, o, &hud) && !hud;
        if (srcWin) {
            memcpy(src, o, sizeof src); drx = brx; dry = bry;
            srcW = u9gl_ui_box_window(under - 1, srcAt);
            srcPx = px; srcPy = py; srcUx = ux; srcUy = uy;
        }
    } else if (!held) {
        g_drag = 0;
    }
    lastUx = ux; lastUy = uy;
    g_lastHit = hit;
    if (hit) {
        *gx = ux / g_writeX;
        *gy = uy / g_writeY;
        if (*gx < 0.0f) *gx = 0.0f;
        if (*gy < 0.0f) *gy = 0.0f;
        if (*gx > 639.9f) *gx = 639.9f;
        if (*gy > 479.9f) *gy = 479.9f;
    }
    if (u9gl_ui_diag_on() && (msg != WM_MOUSEMOVE || (keys & (MK_LBUTTON | MK_RBUTTON)))) {
        float r[4] = { 0, 0, 0, 0 };
        int hud = 0, wr[4] = { 0, 0, 0, 0 }, game;
        uintptr_t w;
        char says[96];
        if (under) u9gl_ui_box_info(under - 1, r, NULL, &hud);
        game = game_widget(*gx, *gy, g_markOnly, &w, wr);
        if (w) snprintf(says, sizeof says, "widget kind %02X [%d,%d-%d,%d]%s",
                        (unsigned)(rd(w + W_KIND) >> 16), wr[0], wr[1], wr[2], wr[3],
                        game < 0 ? " (whole screen)" : "");
        else   snprintf(says, sizeof says, "%s", game < 0 ? "cannot say" : "world");
        if (msg != WM_MOUSEMOVE) u9gl_ui_windows_log();
        u9gl_ui_diag_count();
        u9log_line("UIMOUSE frame %u t=%lu %s keys=%02X picture grid %.1f,%.1f -> engine grid %.1f,%.1f %s;"
                   " under: %s %d [%.0f,%.0f-%.0f,%.0f]; drag %d->%d ratio %.3f,%.3f;"
                   " game there: %s; its picture: %s",
                   u9gl_ui_frame(), (unsigned long)when, msg_name(msg), (unsigned)(keys & 0xFF),
                   (double)gx0, (double)gy0, (double)*gx, (double)*gy,
                   how == 1 ? "BY DRAG DISTANCE" : how == 2 ? "through the box" :
                   how == 3 ? "WORLD, MOVED OFF THE ENGINE'S INTERFACE" :
                   how == 4 ? "WORLD, THE GAME'S WIDGET THERE HIDDEN" :
                   how == 5 ? "UNCHANGED, THE OPEN BOOK'S" : "UNCHANGED",
                   under ? (hud ? "bar" : "window") : "nothing", under - 1,
                   (double)r[0], (double)r[1], (double)r[2], (double)r[3],
                   dragBefore, g_drag, (double)drx, (double)dry, says,
                   !under ? "-" : u9gl_ui_picture_solid(under - 1, ux, uy) ? "solid" : "clear");
        if (behind) {
            hud = 0;
            u9gl_ui_box_info(behind - 1, r, NULL, &hud);
            u9gl_ui_diag_count();
            u9log_line("UIMOUSE frame %u   behind the book there: %s %d [%.0f,%.0f-%.0f,%.0f], which would have"
                       " sent grid x %.1f to %.1f", u9gl_ui_frame(), hud ? "bar" : "window", behind - 1,
                       (double)r[0], (double)r[1], (double)r[2], (double)r[3], (double)gx0, (double)bookX);
        }
    }
}

static LRESULT CALLBACK hook_getmsg(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && (wp & PM_REMOVE) && lp && g_active) {
        MSG *m = (MSG *)lp;
        if (m->message >= WM_MOUSEFIRST && m->message <= 0x209u && m->hwnd == g_game) {
            int   sx = (short)LOWORD(m->lParam) + g_gameOrigin.x;
            int   sy = (short)HIWORD(m->lParam) + g_gameOrigin.y;
            int   pw = g_pic.right - g_pic.left, ph = g_pic.bottom - g_pic.top;
            float gx = (float)(sx - g_pic.left) * 640.0f / (float)pw;
            float gy = (float)(sy - g_pic.top)  * 480.0f / (float)ph;
            int   ex, ey;
            if (gx < 0.0f) gx = 0.0f;
            if (gy < 0.0f) gy = 0.0f;
            if (gx > 639.9f) gx = 639.9f;
            if (gy > 479.9f) gy = 479.9f;
            if (u9gl_ui_active()) ui_message(m->message, m->wParam, m->time, &gx, &gy);
            else { g_markEvent = 0; g_markOnly = 0; }
            ex = (int)(((float)(int)gx + 0.5f) * g_readX);
            ey = (int)(((float)(int)gy + 0.5f) * g_readY);
            g_engPtX = gx * g_writeX; g_engPtY = gy * g_writeY; g_engPtOk = 1;
            if (ex > 32767) ex = 32767;
            if (ey > 32767) ey = 32767;
            m->lParam = MAKELPARAM((WORD)(short)ex, (WORD)(short)ey);
            g_msgsMapped++;
        }
    }
    return CallNextHookEx(g_hook, code, wp, lp);
}

static void hook_remove(void)
{
    g_active = 0;
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = NULL; }
}

static void report(void)
{
    if (!g_enabled) return;
    u9log_line("MOUSEMAP session: %u mouse messages mapped onto the picture, %u cursor"
               " put-backs mapped, %u other SetCursorPos calls passed unchanged",
               g_msgsMapped, g_setsMapped, g_setsPassed);
    if (g_layersN)
        u9log_line("MOUSEMAP session: the interface's layers read %u times, %.3f ms each, at most %.3f",
                   g_layersN, g_layersMs / g_layersN, g_layersMsMax);
    if (g_hideReady)
        u9log_line("MOUSEMAP session: the game's widgets hidden for %u input events,"
                   " %u items aimed afresh on leaving the interface", g_marked, g_reaimed);
    if (g_bookMsgs)
        u9log_line("MOUSEMAP session: %u mouse messages left to an open book as they were, %u of them"
                   " over a window or bar drawn behind it", g_bookMsgs, g_bookSaved);
}

static int near1(float a, float b) { float d = a - b; return d > -1.0f && d < 1.0f; }

void u9gl_mousemap_tick(void)
{
    static unsigned logged;
    uintptr_t app, cam;
    HWND   w;
    RECT   cr, pic;
    POINT  tl = {0, 0};
    float  rx, ry, wx, wy;
    int    active, pw, ph;

    if (!g_enabled || !o_setCursor) return;

    app = rd(APP_OBJECT);
    w   = app ? (HWND)(uintptr_t)rd(app + APP_HWND) : NULL;
    cam = app ? rd(app + APP_CAMERA) : 0;
    if (!w || !IsWindow(w) || !cam) { g_active = 0; return; }

    if (!g_hookState) {
        HMODULE mod = NULL;
        DWORD tid = GetWindowThreadProcessId(w, NULL);
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)(void *)hook_getmsg, &mod);
        g_hook = SetWindowsHookExA(WH_GETMESSAGE, hook_getmsg, mod, tid);
        if (!g_hook) {
            g_hookState = -1;
            u9log_line("MOUSEMAP SetWindowsHookEx FAILED, err=%lu - the mouse is measured"
                       " on the game window as stock", (unsigned long)GetLastError());
        } else {
            g_hookState = 1;
            u9life_push("mouse map message hook", hook_remove);
        }
    }
    if (g_hookState != 1) { g_active = 0; return; }

    wx = rdf(cam + CAM_SCALE_X);
    wy = rdf(cam + CAM_SCALE_Y);
    if (!(wx > 0.01f && wx < 100.0f && wy > 0.01f && wy < 100.0f)) { g_active = 0; return; }
    if (read_ok(cam + CAM_SCALED, 1) && *(const volatile uint8_t *)(cam + CAM_SCALED)) {
        rx = wx; ry = wy;
    } else {
        rx = 1.0f; ry = 1.0f;
    }
    if (!GetClientRect(w, &cr) || !ClientToScreen(w, &tl) ||
        !u9gl_picture_screen_rect(&pic)) {
        g_active = 0;
        return;
    }
    pw = pic.right - pic.left;
    ph = pic.bottom - pic.top;
    if (pw < 16 || ph < 16) { g_active = 0; return; }

    active = !(pic.left == tl.x && pic.top == tl.y &&
               near1((float)pw, 640.0f * rx) && near1((float)ph, 480.0f * ry) &&
               near1(rx, wx) && near1(ry, wy));
    if (u9gl_ui_active()) active = 1;

    g_game = w;
    g_gameOrigin = tl;
    g_pic = pic;
    g_readX = rx;  g_readY = ry;
    g_writeX = wx; g_writeY = wy;
    if (active != g_active && logged < 20) {
        logged++;
        if (active)
            u9log_line("MOUSEMAP on: the engine measures the mouse at %.0fx%.0f on its window"
                       " (%ldx%ld at %ld,%ld), the picture is %dx%d at %ld,%ld - the mouse is"
                       " measured on the picture", 640.0f * rx, 480.0f * ry, cr.right,
                       cr.bottom, tl.x, tl.y, pw, ph, pic.left, pic.top);
        else
            u9log_line("MOUSEMAP off: the picture is the engine's window, at its size");
    }
    g_active = active;
}

void u9gl_mousemap_narrow_clip(RECT *rc)
{
    RECT r;
    if (!g_active || !rc) return;
    if (IntersectRect(&r, rc, &g_pic)) *rc = r;
}

void u9gl_mousemap_install(void)
{
    static uint8_t     expect[4];
    static U9PatchSpec spec;
    HMODULE  user = GetModuleHandleA("user32.dll");
    FARPROC  real = user ? GetProcAddress(user, "SetCursorPos") : 0;
    uintptr_t at  = u9sym(U9SYM_IAT_SETCURSORPOS);
    uint32_t held;
    void    *prev;

    g_enabled = u9cfg_int("gl_mouse_map", 1) != 0;
    g_diagUi = u9cfg_int("diag_ui_mouse", 0) != 0;
    if (g_enabled && u9gl_ui_active()) { hittest_resolve(); hide_install(); reaim_install(); }
    if (g_diagUi)
        u9log_line("UIMOUSE diag_ui_mouse on: mouse messages, cursor put-backs and the drawn cursor"
                   " while the interface is reshaped (ui_unstretch), at most %u lines", UI_DIAG_MAX);
    if (!g_enabled) {
        u9log_line("MOUSEMAP off by config - the mouse is measured on the game window, as"
                   " stock (an engine size the picture does not have can spin the camera)");
        return;
    }
    if (!real || !at) {
        u9log_line("MOUSEMAP NOT installed: SetCursorPos or its import slot not resolved");
        g_enabled = 0;
        return;
    }
    held = *(const volatile uint32_t *)at;
    if (held != (uint32_t)(uintptr_t)real) {
        HMODULE owner = 0;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCSTR)(uintptr_t)held, &owner) || !owner ||
            owner == GetModuleHandleA(0)) {
            u9log_line("MOUSEMAP NOT installed: u9.exe's SetCursorPos slot holds %08X, which"
                       " no loaded module owns", (unsigned)held);
            g_enabled = 0;
            return;
        }
        u9log_line("MOUSEMAP u9.exe's SetCursorPos already goes to %08X - chained through it",
                   (unsigned)held);
    }
    memcpy(expect, &held, 4);
    spec = (U9PatchSpec){ "MOUSEMAP_SETCURSORPOS", U9PATCH_VTABLE, U9SYM_IAT_SETCURSORPOS,
                          4, expect, 4, U9PF_EXCLUSIVE };
    prev = u9patch_install(&spec, (void *)h_setCursor);
    if (!prev) {
        u9log_line("MOUSEMAP NOT installed: the SetCursorPos slot was refused (see the"
                   " manifest)");
        g_enabled = 0;
        return;
    }
    o_setCursor = (SetCursorPosFn)prev;
    u9life_push_at_exit("mouse map report", report);
    u9log_line("MOUSEMAP installed: where the picture is not the game window at the engine's"
               " size, the mouse is measured on the picture (6 cursor put-backs mapped)");
}
