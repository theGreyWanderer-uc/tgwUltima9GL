#define U9GL_GLAPI_NO_MACROS
#define U9GL_API_IMPL
#include "glapi.h"
#include "glqueue.h"

U9GlApi u9gl_api = {
    .AlphaFunc = glAlphaFunc,
    .Begin = glBegin,
    .BindTexture = glBindTexture,
    .BlendFunc = glBlendFunc,
    .CallLists = glCallLists,
    .Clear = glClear,
    .ClearColor = glClearColor,
    .ClearDepth = glClearDepth,
    .Color3f = glColor3f,
    .Color4f = glColor4f,
    .ColorMask = glColorMask,
    .ColorPointer = glColorPointer,
    .DeleteLists = glDeleteLists,
    .DeleteTextures = glDeleteTextures,
    .DepthFunc = glDepthFunc,
    .DepthMask = glDepthMask,
    .Disable = glDisable,
    .DisableClientState = glDisableClientState,
    .DrawArrays = glDrawArrays,
    .DrawBuffer = glDrawBuffer,
    .DrawElements = glDrawElements,
    .Enable = glEnable,
    .EnableClientState = glEnableClientState,
    .End = glEnd,
    .Fogf = glFogf,
    .Fogfv = glFogfv,
    .Fogi = glFogi,
    .FrontFace = glFrontFace,
    .GenLists = glGenLists,
    .GenTextures = glGenTextures,
    .GetError = glGetError,
    .GetFloatv = glGetFloatv,
    .GetIntegerv = glGetIntegerv,
    .GetString = glGetString,
    .GetTexImage = glGetTexImage,
    .GetTexLevelParameteriv = glGetTexLevelParameteriv,
    .Hint = glHint,
    .IsEnabled = glIsEnabled,
    .LineWidth = glLineWidth,
    .ListBase = glListBase,
    .LoadIdentity = glLoadIdentity,
    .MatrixMode = glMatrixMode,
    .Ortho = glOrtho,
    .PixelStorei = glPixelStorei,
    .PolygonMode = glPolygonMode,
    .PopAttrib = glPopAttrib,
    .PopClientAttrib = glPopClientAttrib,
    .PopMatrix = glPopMatrix,
    .PushAttrib = glPushAttrib,
    .PushClientAttrib = glPushClientAttrib,
    .PushMatrix = glPushMatrix,
    .RasterPos2f = glRasterPos2f,
    .ReadBuffer = glReadBuffer,
    .ReadPixels = glReadPixels,
    .Scissor = glScissor,
    .ShadeModel = glShadeModel,
    .TexCoord2f = glTexCoord2f,
    .TexCoordPointer = glTexCoordPointer,
    .TexEnvi = glTexEnvi,
    .TexImage2D = glTexImage2D,
    .TexParameterf = glTexParameterf,
    .TexParameterfv = glTexParameterfv,
    .TexParameteri = glTexParameteri,
    .TexSubImage2D = glTexSubImage2D,
    .Vertex2f = glVertex2f,
    .VertexPointer = glVertexPointer,
    .Viewport = glViewport
};

U9GlApi u9gl_real;

static void __attribute__((constructor)) real_init(void)
{
    u9gl_real = u9gl_api;
}

void *u9gl_getproc_raw(const char *name)
{
    INT_PTR p;
    u9q_acquire();
    p = (INT_PTR)wglGetProcAddress(name);
    return p >= -1 && p <= 3 ? NULL : (void *)p;
}

void *u9gl_getproc(const char *name)
{
    INT_PTR p;
    u9q_record_install();
    u9q_acquire();
    p = (INT_PTR)wglGetProcAddress(name);
    if (p >= -1 && p <= 3) return NULL;
    return u9q_wrap_proc((void *)p, name);
}
