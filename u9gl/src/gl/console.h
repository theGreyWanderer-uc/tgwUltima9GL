#ifndef U9GL_CONSOLE_H
#define U9GL_CONSOLE_H

void u9console_install(void);

void u9console_draw(int surfW, int surfH);

void u9console_notice(const char *fmt, ...);

int u9console_travel(int map, float x, float y, float z);
int u9console_travel_busy(void);
int u9console_is_open(void);
int u9console_current_map(void);
void u9console_run(const char *line);
#include <windows.h>
HWND u9console_game_window(void);

void u9selfsample_after(unsigned seconds, void (*out)(const char *fmt, ...));
void u9selfsample_poll(void);

#endif
