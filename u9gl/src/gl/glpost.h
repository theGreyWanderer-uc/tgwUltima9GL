#ifndef U9GL_GLPOST_H
#define U9GL_GLPOST_H

typedef struct {
    int   valid;
    int   depthMode;
    float zRef, zFar;
    int   vx, vy, vw, vh;
    float engineW, engineH;
    float sx, sy, cx, cy;
    float m[12];
} U9FrameView;

/* Screen vertex (x, y, ?, ?, ?, ?, 1/w) -> world position. The three divisions of the plain
   formula (1/q, /sx, /sy) fold into one: the per-view factors are kept (they only change
   when the view does, which a 16-float compare tells) and the vertex costs one division and
   a few multiply-adds. Results differ from the plain formula only in the last float digit. */
#include <string.h>
typedef struct { float key[16]; float a[3], b[3], c[3]; int ok; } U9WorldXf;
static inline int u9_world_of(U9WorldXf *xf, const U9FrameView *v, const float *f, float out[3])
{
    float q = f[6], w, dx, dy;
    if (q == 0.0f) return 0;
    if (!xf->ok || memcmp(xf->key, &v->sx, sizeof xf->key) != 0) {
        int k;
        memcpy(xf->key, &v->sx, sizeof xf->key);
        for (k = 0; k < 3; k++) {
            xf->a[k] = v->m[k * 4] / v->sx;
            xf->b[k] = v->m[k * 4 + 2] / v->sy;
            xf->c[k] = v->m[k * 4 + 1];
        }
        xf->ok = 1;
    }
    w = 1.0f / q;
    dx = f[0] - v->cx;
    dy = v->cy - f[1];
    out[0] = w * (xf->a[0] * dx + xf->b[0] * dy + xf->c[0]) + v->m[3];
    out[1] = w * (xf->a[1] * dx + xf->b[1] * dy + xf->c[1]) + v->m[7];
    out[2] = w * (xf->a[2] * dx + xf->b[2] * dy + xf->c[2]) + v->m[11];
    return 1;
}

int u9gl_frame_view(U9FrameView *out);

void u9wz_draw(const U9FrameView *v, int surfW, int surfH, int scale);

int u9glpost_point_covered(const U9FrameView *v, const float p[3], float margin);

unsigned u9glpost_exact_tex(void);

void u9glpost_init(void);

void u9glpost_install_hooks(void);

void u9glpost_begin(int surfW, int surfH, int *frameW, int *frameH);

void u9glpost_end(int surfW, int surfH);

int u9glpost_owns_gamma(void);

void u9glpost_release(void);

void u9glpost_albedo_targets(int on);

void u9glpost_pool_command(const char *arg, void (*out)(const char *fmt, ...));

void u9glpost_command(const char *arg, void (*out)(const char *fmt, ...));

void u9glpost_report(void);

#endif
