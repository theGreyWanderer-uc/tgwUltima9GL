#ifndef U9GL_GLQUEUE_H
#define U9GL_GLQUEUE_H

#include <windows.h>

void *u9q_wrap_proc(void *real, const char *name);
void u9q_record_install(void);
void u9q_flush(void);
int  u9q_record_frame_end(unsigned frame, int present);
int  u9q_async(void);
void u9q_call(void (*fn)(unsigned long), unsigned long arg);
HGLRC u9q_current_context(void);
HDC   u9q_current_dc(void);
void u9q_acquire(void);
int  u9q_have_context(void);
HDC  u9gl_device_context(void);
void u9q_region(const void *base, unsigned bytes);
void u9gl_verts_frame_done(void);
void u9q_stable_off(void);
void u9q_stable_on(void);
void u9q_wait_idle(void);
int  u9q_recording(void);

#endif
