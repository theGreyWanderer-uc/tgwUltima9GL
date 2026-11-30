#ifndef U9GL_GLAPI_H
#define U9GL_GLAPI_H

/* Every OpenGL call of the renderer goes through this table, and every extension entry point
   through u9gl_getproc(). Today the table holds the real functions, so nothing changes; it is
   the one place where the calls can later be taken over (queued for a render thread). */

#include <windows.h>
#include <GL/gl.h>

typedef struct {
    __typeof__(glAlphaFunc) *AlphaFunc;
    __typeof__(glBegin) *Begin;
    __typeof__(glBindTexture) *BindTexture;
    __typeof__(glBlendFunc) *BlendFunc;
    __typeof__(glCallLists) *CallLists;
    __typeof__(glClear) *Clear;
    __typeof__(glClearColor) *ClearColor;
    __typeof__(glClearDepth) *ClearDepth;
    __typeof__(glColor3f) *Color3f;
    __typeof__(glColor4f) *Color4f;
    __typeof__(glColorMask) *ColorMask;
    __typeof__(glColorPointer) *ColorPointer;
    __typeof__(glDeleteLists) *DeleteLists;
    __typeof__(glDeleteTextures) *DeleteTextures;
    __typeof__(glDepthFunc) *DepthFunc;
    __typeof__(glDepthMask) *DepthMask;
    __typeof__(glDisable) *Disable;
    __typeof__(glDisableClientState) *DisableClientState;
    __typeof__(glDrawArrays) *DrawArrays;
    __typeof__(glDrawBuffer) *DrawBuffer;
    __typeof__(glDrawElements) *DrawElements;
    __typeof__(glEnable) *Enable;
    __typeof__(glEnableClientState) *EnableClientState;
    __typeof__(glEnd) *End;
    __typeof__(glFogf) *Fogf;
    __typeof__(glFogfv) *Fogfv;
    __typeof__(glFogi) *Fogi;
    __typeof__(glFrontFace) *FrontFace;
    __typeof__(glGenLists) *GenLists;
    __typeof__(glGenTextures) *GenTextures;
    __typeof__(glGetError) *GetError;
    __typeof__(glGetFloatv) *GetFloatv;
    __typeof__(glGetIntegerv) *GetIntegerv;
    __typeof__(glGetString) *GetString;
    __typeof__(glGetTexImage) *GetTexImage;
    __typeof__(glGetTexLevelParameteriv) *GetTexLevelParameteriv;
    __typeof__(glHint) *Hint;
    __typeof__(glIsEnabled) *IsEnabled;
    __typeof__(glLineWidth) *LineWidth;
    __typeof__(glListBase) *ListBase;
    __typeof__(glLoadIdentity) *LoadIdentity;
    __typeof__(glMatrixMode) *MatrixMode;
    __typeof__(glOrtho) *Ortho;
    __typeof__(glPixelStorei) *PixelStorei;
    __typeof__(glPolygonMode) *PolygonMode;
    __typeof__(glPopAttrib) *PopAttrib;
    __typeof__(glPopClientAttrib) *PopClientAttrib;
    __typeof__(glPopMatrix) *PopMatrix;
    __typeof__(glPushAttrib) *PushAttrib;
    __typeof__(glPushClientAttrib) *PushClientAttrib;
    __typeof__(glPushMatrix) *PushMatrix;
    __typeof__(glRasterPos2f) *RasterPos2f;
    __typeof__(glReadBuffer) *ReadBuffer;
    __typeof__(glReadPixels) *ReadPixels;
    __typeof__(glScissor) *Scissor;
    __typeof__(glShadeModel) *ShadeModel;
    __typeof__(glTexCoord2f) *TexCoord2f;
    __typeof__(glTexCoordPointer) *TexCoordPointer;
    __typeof__(glTexEnvi) *TexEnvi;
    __typeof__(glTexImage2D) *TexImage2D;
    __typeof__(glTexParameterf) *TexParameterf;
    __typeof__(glTexParameterfv) *TexParameterfv;
    __typeof__(glTexParameteri) *TexParameteri;
    __typeof__(glTexSubImage2D) *TexSubImage2D;
    __typeof__(glVertex2f) *Vertex2f;
    __typeof__(glVertexPointer) *VertexPointer;
    __typeof__(glViewport) *Viewport;
} U9GlApi;

extern U9GlApi u9gl_api;   /* what the code calls; the recorder may swap entries */
extern U9GlApi u9gl_real;  /* always the real functions */

/* wglGetProcAddress, with the "not there" answers (0, 1, 2, 3, -1) turned into NULL. */
void *u9gl_getproc(const char *name);

#ifndef U9GL_GLAPI_NO_MACROS
#define glAlphaFunc (u9gl_api.AlphaFunc)
#define glBegin (u9gl_api.Begin)
#define glBindTexture (u9gl_api.BindTexture)
#define glBlendFunc (u9gl_api.BlendFunc)
#define glCallLists (u9gl_api.CallLists)
#define glClear (u9gl_api.Clear)
#define glClearColor (u9gl_api.ClearColor)
#define glClearDepth (u9gl_api.ClearDepth)
#define glColor3f (u9gl_api.Color3f)
#define glColor4f (u9gl_api.Color4f)
#define glColorMask (u9gl_api.ColorMask)
#define glColorPointer (u9gl_api.ColorPointer)
#define glDeleteLists (u9gl_api.DeleteLists)
#define glDeleteTextures (u9gl_api.DeleteTextures)
#define glDepthFunc (u9gl_api.DepthFunc)
#define glDepthMask (u9gl_api.DepthMask)
#define glDisable (u9gl_api.Disable)
#define glDisableClientState (u9gl_api.DisableClientState)
#define glDrawArrays (u9gl_api.DrawArrays)
#define glDrawBuffer (u9gl_api.DrawBuffer)
#define glDrawElements (u9gl_api.DrawElements)
#define glEnable (u9gl_api.Enable)
#define glEnableClientState (u9gl_api.EnableClientState)
#define glEnd (u9gl_api.End)
#define glFogf (u9gl_api.Fogf)
#define glFogfv (u9gl_api.Fogfv)
#define glFogi (u9gl_api.Fogi)
#define glFrontFace (u9gl_api.FrontFace)
#define glGenLists (u9gl_api.GenLists)
#define glGenTextures (u9gl_api.GenTextures)
#define glGetError (u9gl_api.GetError)
#define glGetFloatv (u9gl_api.GetFloatv)
#define glGetIntegerv (u9gl_api.GetIntegerv)
#define glGetString (u9gl_api.GetString)
#define glGetTexImage (u9gl_api.GetTexImage)
#define glGetTexLevelParameteriv (u9gl_api.GetTexLevelParameteriv)
#define glHint (u9gl_api.Hint)
#define glIsEnabled (u9gl_api.IsEnabled)
#define glLineWidth (u9gl_api.LineWidth)
#define glListBase (u9gl_api.ListBase)
#define glLoadIdentity (u9gl_api.LoadIdentity)
#define glMatrixMode (u9gl_api.MatrixMode)
#define glOrtho (u9gl_api.Ortho)
#define glPixelStorei (u9gl_api.PixelStorei)
#define glPolygonMode (u9gl_api.PolygonMode)
#define glPopAttrib (u9gl_api.PopAttrib)
#define glPopClientAttrib (u9gl_api.PopClientAttrib)
#define glPopMatrix (u9gl_api.PopMatrix)
#define glPushAttrib (u9gl_api.PushAttrib)
#define glPushClientAttrib (u9gl_api.PushClientAttrib)
#define glPushMatrix (u9gl_api.PushMatrix)
#define glRasterPos2f (u9gl_api.RasterPos2f)
#define glReadBuffer (u9gl_api.ReadBuffer)
#define glReadPixels (u9gl_api.ReadPixels)
#define glScissor (u9gl_api.Scissor)
#define glShadeModel (u9gl_api.ShadeModel)
#define glTexCoord2f (u9gl_api.TexCoord2f)
#define glTexCoordPointer (u9gl_api.TexCoordPointer)
#define glTexEnvi (u9gl_api.TexEnvi)
#define glTexImage2D (u9gl_api.TexImage2D)
#define glTexParameterf (u9gl_api.TexParameterf)
#define glTexParameterfv (u9gl_api.TexParameterfv)
#define glTexParameteri (u9gl_api.TexParameteri)
#define glTexSubImage2D (u9gl_api.TexSubImage2D)
#define glVertex2f (u9gl_api.Vertex2f)
#define glVertexPointer (u9gl_api.VertexPointer)
#define glViewport (u9gl_api.Viewport)

#endif
#endif
