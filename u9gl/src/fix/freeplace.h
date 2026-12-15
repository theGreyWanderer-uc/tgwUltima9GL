#ifndef U9_FREEPLACE_H
#define U9_FREEPLACE_H

void u9freeplace_install(void);

int u9freeplace_owns(void *win);
int u9freeplace_shown(void *win, int x, int y);

#endif
