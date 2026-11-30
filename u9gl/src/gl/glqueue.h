#ifndef U9GL_GLQUEUE_H
#define U9GL_GLQUEUE_H

#include <windows.h>

/* Step 2, part 1 of the render thread: a command queue and a worker thread that
   executes it through the u9gl_api table. This part only proves the hand-over of the
   OpenGL context between threads, using a few harmless state calls. It is off unless
   gl_render_thread_test = 1 (u9gl.diag.ini). */

/* Called once per frame, after SwapBuffers, by the game thread while it holds the
   context. Releases the context, lets the worker take it, run the queued calls and
   give it back, then takes it again. w/h = the frame size, for the state check. */
void u9q_test_handover(HDC dc, HGLRC rc, int w, int h);

/* Part 2a: with gl_record = 1, queue the plain calls. Install once (first call wins),
   flush at the end of every frame before SwapBuffers. */
void u9q_record_install(void);
void u9q_flush(void);
/* Returns 1 if the frame was also presented (render thread), else 0: the caller swaps. */
int  u9q_record_frame_end(unsigned frame);
/* The game thread needs the OpenGL context itself (render thread only; else a no-op). */
void u9q_acquire(void);
/* Is there an OpenGL context for this code to draw with? (the worker thread may own it) */
int  u9q_have_context(void);
HDC  u9gl_device_context(void);
/* Draws whose arrays lie inside [base, base+bytes) are recorded as a pointer, not a copy. The
   memory must stay unchanged until the worker is done (u9q_wait_idle). base NULL = none. */
void u9q_region(const void *base, unsigned bytes);
/* Bracket code that changes vertices in place around a draw: those draws are copied. */
void u9q_stable_off(void);
void u9q_stable_on(void);
/* Wait until the worker has played everything it was sent. */
void u9q_wait_idle(void);
int  u9q_recording(void);   /* 1 when gl_record is on */

#endif
