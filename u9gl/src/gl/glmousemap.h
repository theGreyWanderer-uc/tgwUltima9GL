#ifndef U9GL_MOUSEMAP_H
#define U9GL_MOUSEMAP_H

#include <windows.h>

void u9gl_mousemap_install(void);

void u9gl_mousemap_tick(void);

int u9gl_mousemap_last_hit(void);

void u9gl_mousemap_narrow_clip(RECT *rc);

#endif
