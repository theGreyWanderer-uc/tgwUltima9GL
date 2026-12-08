#ifndef U9GL_MOUSEMAP_H
#define U9GL_MOUSEMAP_H

#include <windows.h>
#include <stdint.h>

void u9gl_mousemap_install(void);

void u9gl_mousemap_tick(void);

void u9gl_mousemap_narrow_clip(RECT *rc);

int u9gl_mousemap_last_hit(void);

int u9gl_ui_active(void);
int u9gl_ui_unmap(float *x, float *y, float *rx, float *ry);
int u9gl_ui_fwd(float *x, float *y);
int u9gl_ui_world_point(float *x, float *y);
#define U9UI_NO_WINDOWS 1u
int u9gl_ui_game_hit(float gx, float gy, uintptr_t only);
enum { U9UI_OTHER, U9UI_WINDOW , U9UI_ICON };
typedef struct {
    uintptr_t widget;
    int       what;
    int       framed;
    float     x, y, w, h;
    int       tiles;
    short     tex[6];
} U9UiLayer;
int u9gl_ui_layers(U9UiLayer *out, int max);
void u9gl_mousemap_event_point(float *x, float *y);
int u9gl_ui_picture_solid(int k, float x, float y);

int      u9gl_ui_diag_on(void);
void     u9gl_ui_diag_count(void);
int      u9gl_mousemap_dragging(void);
int      u9gl_mousemap_pointer(float *x, float *y);
int      u9gl_mousemap_engine_point(float *x, float *y);
unsigned u9gl_ui_frame(void);
int      u9gl_ui_box_info(int k, float r[4], float o[4], int *hud);
int      u9gl_ui_window_moved(const float o[4]);
uintptr_t u9gl_ui_box_window(int k, int at[2]);
int      u9gl_ui_window_at(uintptr_t widget, int at[2]);
int      u9gl_ui_drag(uintptr_t widget, const int at[2], float *dx);
void     u9gl_ui_windows_log(void);

#endif
