/*
 * tkWaylandRenderGL.c --
 *
 *	The GL device of the Wayland port (see tkWaylandRender.h).  It has
 *	the code of the port that calls OpenGL ES and EGL:
 *
 *	- The output of a window: a wl_egl_window, an EGL surface, and an
 *	  EGL context.  The contexts of all windows share their objects
 *	  with the context of the first window.
 *	- The renderers: a NanoVG context on OpenGL ES 3.
 *	- The targets: a framebuffer object with a texture and a stencil
 *	  buffer, made by nanovg_gl_utils.h.
 *	- The copy and the read of pixels, with glBlitFramebuffer and
 *	  glReadPixels.  GL rows go from the bottom up, so each procedure
 *	  turns the y-down coordinates of the interface around.
 *	- The clip mask: rectangles drawn into the depth buffer, which the
 *	  depth test then keeps NanoVG out of.
 *	- The present: a blit of the target to the back buffer, and a swap
 *	  with the damage of eglSwapBuffersWithDamageKHR if EGL has it.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#define GL_GLEXT_PROTOTYPES
#define NANOVG_GLES3_IMPLEMENTATION

#include "tkInt.h"
#include "tkWaylandInt.h"
#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <wayland-egl.h>
#include "nanovg.h"
#include "nanovg_gl.h"
#include "nanovg_gl_utils.h"

#define VG(r)	((NVGcontext *) (r)->data)
#define FB(t)	((NVGLUframebuffer *) (t)->data)

/*
 * The EGL objects of a window.
 */

typedef struct GLOutput {
    struct wl_egl_window *eglWindow;
    EGLSurface eglSurface;
    EGLContext eglContext;
    int intervalSet;		/* The swap interval of the surface is 0. */
} GLOutput;

#define OUTPUT(win)	((GLOutput *) (win)->output)

/*
 * All the targets that exist.  The free of a renderer clears the renderer
 * of its targets: their GL objects are gone with its NanoVG context.
 */

static Tcl_HashTable allTargets;
static int allTargetsInit = 0;

/*
 * The GL objects of a renderer.  They belong to the context of its owner:
 * framebuffer objects and vertex arrays are not shared between contexts.
 */

typedef struct GLRenderer {
    GLuint scratchFbo;		/* A copy within one target goes through */
    GLuint scratchTex;		/* this texture. */
    int scratchW, scratchH;
    GLuint clipProgram;		/* Draws the clip mask. */
    GLuint clipVAO;
    GLuint clipVBO;
    GLint fbSizeUniform;
} GLRenderer;

static EGLDisplay eglDpy = EGL_NO_DISPLAY;
static EGLConfig eglCfg = NULL;

/*
 * The start of EGL in the background (GLPrepare): the thread, and a
 * context that it made.  The first window takes that context.
 */

static Tcl_ThreadId startThread;
static int startState = 0;	/* 0: none, 1: running, 2: joined. */
static int startResult = 0;
static EGLContext startContext = EGL_NO_CONTEXT;

/*
 *----------------------------------------------------------------------
 *
 * GLInit, GLTerminate --
 *
 *	Open the EGL display of the connection and choose the one config
 *	that all the windows use; close it after the last window.
 *
 *----------------------------------------------------------------------
 */

static int
GLStart(void)
{
    static const EGLint configAttribs[] = {
	EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
	EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
	EGL_RED_SIZE, 8,
	EGL_GREEN_SIZE, 8,
	EGL_BLUE_SIZE, 8,
	EGL_ALPHA_SIZE, 8,
	EGL_DEPTH_SIZE, 24,
	EGL_STENCIL_SIZE, 8,
	EGL_NONE
    };
    PFNEGLGETPLATFORMDISPLAYEXTPROC getPlatformDisplay;
    EGLint major, minor, count = 0;

    if (eglDpy != EGL_NO_DISPLAY) {
	return 1;
    }
    TkWlTimeMark("egl: start");
    getPlatformDisplay = (PFNEGLGETPLATFORMDISPLAYEXTPROC)
	    eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (getPlatformDisplay) {
	eglDpy = getPlatformDisplay(EGL_PLATFORM_WAYLAND_EXT,
		TkWlGetDisplay(), NULL);
    } else {
	eglDpy = eglGetDisplay((EGLNativeDisplayType) TkWlGetDisplay());
    }
    if (eglDpy == EGL_NO_DISPLAY || !eglInitialize(eglDpy, &major, &minor)) {
	eglDpy = EGL_NO_DISPLAY;
	return 0;
    }
    if (!eglBindAPI(EGL_OPENGL_ES_API)
	    || !eglChooseConfig(eglDpy, configAttribs, &eglCfg, 1, &count)
	    || count < 1) {
	eglTerminate(eglDpy);
	eglDpy = EGL_NO_DISPLAY;
	return 0;
    }
    TkWlTimeMark("egl");
    return 1;
}

/*
 * The thread of GLPrepare.  It opens the EGL display, and makes a context
 * current once with no surface: the first context of a process loads the
 * most of the driver.  Then it releases the context for the main thread.
 * It calls no function of Tcl.
 */

static Tcl_ThreadCreateType
GLStartThread(
    void *arg)
{
    static const EGLint contextAttribs[] = {
	EGL_CONTEXT_CLIENT_VERSION, 2,
	EGL_NONE
    };
    const char *ext;

    (void) arg;
    startResult = GLStart();
    if (!startResult) {
	TCL_THREAD_CREATE_RETURN;
    }
    startContext = eglCreateContext(eglDpy, eglCfg, EGL_NO_CONTEXT,
	    contextAttribs);
    ext = eglQueryString(eglDpy, EGL_EXTENSIONS);
    if (startContext != EGL_NO_CONTEXT && ext
	    && strstr(ext, "EGL_KHR_surfaceless_context")) {
	eglMakeCurrent(eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE, startContext);
	glGetString(GL_VERSION);
	eglMakeCurrent(eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE,
		EGL_NO_CONTEXT);
    }
    if (startContext != EGL_NO_CONTEXT) {
	eglDestroyContext(eglDpy, startContext);
	startContext = EGL_NO_CONTEXT;
    }
    eglReleaseThread();
    TCL_THREAD_CREATE_RETURN;
}

/*
 * GLPrepare starts EGL in a thread while Tk loads its library.  EGL uses
 * its own event queue of the connection, so the main thread can use the
 * connection at the same time.
 */

static void
GLPrepare(void)
{
    if (startState == 0 && eglDpy == EGL_NO_DISPLAY) {
	if (Tcl_CreateThread(&startThread, GLStartThread, NULL,
		TCL_THREAD_STACK_DEFAULT, TCL_THREAD_JOINABLE) == TCL_OK) {
	    startState = 1;
	}
    }
}

static int
GLInit(void)
{
    if (startState == 1) {
	Tcl_JoinThread(startThread, NULL);
	startState = 2;
	TkWlTimeMark("egl: joined");
	if (startResult) {
	    eglBindAPI(EGL_OPENGL_ES_API);
	}
	return startResult;
    }
    return GLStart();
}

static void
GLTerminate(void)
{
    if (startState == 1) {
	Tcl_JoinThread(startThread, NULL);
	startState = 2;
    }
    if (eglDpy != EGL_NO_DISPLAY) {
	eglMakeCurrent(eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE,
		EGL_NO_CONTEXT);
	if (startContext != EGL_NO_CONTEXT) {
	    eglDestroyContext(eglDpy, startContext);
	    startContext = EGL_NO_CONTEXT;
	}
	eglTerminate(eglDpy);
	eglDpy = EGL_NO_DISPLAY;
    }
    if (allTargetsInit) {
	Tcl_HashEntry *hPtr;
	Tcl_HashSearch search;

	/* The targets that are left have no context to go back to. */
	for (hPtr = Tcl_FirstHashEntry(&allTargets, &search); hPtr != NULL;
		hPtr = Tcl_NextHashEntry(&search)) {
	    ((TkWlTarget *) Tcl_GetHashKey(&allTargets, hPtr))->r = NULL;
	}
	Tcl_DeleteHashTable(&allTargets);
	allTargetsInit = 0;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * GLAttachWindow, GLDetachWindow, GLResizeWindow --
 *
 *	Make, free, and resize the EGL objects of a window.  The context of
 *	a window shares its objects with the context of share.
 *
 *----------------------------------------------------------------------
 */

static int
GLAttachWindow(
    TkWlWindow *win,
    TkWlWindow *share)
{
    static const EGLint contextAttribs[] = {
	EGL_CONTEXT_CLIENT_VERSION, 2,
	EGL_NONE
    };
    GLOutput *out;

    if (eglDpy == EGL_NO_DISPLAY) {
	return 0;
    }
    out = (GLOutput *) ckalloc(sizeof(GLOutput));
    out->eglSurface = EGL_NO_SURFACE;
    out->intervalSet = 0;
    out->eglWindow = wl_egl_window_create(win->surface, win->fbWidth,
	    win->fbHeight);
    if (startContext != EGL_NO_CONTEXT && !(share && share->output)) {
	out->eglContext = startContext;
	startContext = EGL_NO_CONTEXT;
    } else {
	out->eglContext = eglCreateContext(eglDpy, eglCfg,
		(share && share->output) ? OUTPUT(share)->eglContext
		: EGL_NO_CONTEXT, contextAttribs);
    }
    if (out->eglWindow && out->eglContext != EGL_NO_CONTEXT) {
	out->eglSurface = eglCreateWindowSurface(eglDpy, eglCfg,
		(EGLNativeWindowType) out->eglWindow, NULL);
    }
    if (out->eglSurface == EGL_NO_SURFACE) {
	if (out->eglContext != EGL_NO_CONTEXT) {
	    eglDestroyContext(eglDpy, out->eglContext);
	}
	if (out->eglWindow) {
	    wl_egl_window_destroy(out->eglWindow);
	}
	ckfree(out);
	return 0;
    }
    win->output = out;
    return 1;
}

static void
GLDetachWindow(
    TkWlWindow *win)
{
    GLOutput *out = OUTPUT(win);

    if (out == NULL) {
	return;
    }

    /*
     * A context that is current stays alive until it is released.
     */
    if (eglGetCurrentContext() == out->eglContext) {
	eglMakeCurrent(eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE,
		EGL_NO_CONTEXT);
    }
    eglDestroySurface(eglDpy, out->eglSurface);
    eglDestroyContext(eglDpy, out->eglContext);
    wl_egl_window_destroy(out->eglWindow);
    ckfree(out);
    win->output = NULL;
}

static void
GLResizeWindow(
    TkWlWindow *win,
    int width,
    int height)
{
    if (win->output && OUTPUT(win)->eglWindow) {
	wl_egl_window_resize(OUTPUT(win)->eglWindow, width, height, 0, 0);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * GLMakeCurrent, GLSwapWindow --
 *
 *	Make the context of a window current, or no context for NULL.  The
 *	first time, set the swap interval of its surface to 0: Tk paces the
 *	presents with frame callbacks.  Swap the buffers of a window.
 *
 *----------------------------------------------------------------------
 */

static void
GLMakeCurrent(
    TkWlWindow *win)
{
    if (eglDpy == EGL_NO_DISPLAY) {
	return;
    }
    if (win && win->output) {
	GLOutput *out = OUTPUT(win);

	eglMakeCurrent(eglDpy, out->eglSurface, out->eglSurface,
		out->eglContext);
	if (!out->intervalSet) {
	    eglSwapInterval(eglDpy, 0);
	    out->intervalSet = 1;
	}
    } else {
	eglMakeCurrent(eglDpy, EGL_NO_SURFACE, EGL_NO_SURFACE,
		EGL_NO_CONTEXT);
    }
}

static void
GLSwapWindow(
    TkWlWindow *win)
{
    if (win->output) {
	eglSwapBuffers(eglDpy, OUTPUT(win)->eglSurface);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * GLInitRenderer, GLFreeRenderer --
 *
 *	Make and free the NanoVG context of a renderer.  The context of the
 *	owner must be current.
 *
 *----------------------------------------------------------------------
 */

static int
GLInitRenderer(
    TkWlRenderer *r,
    int flags)
{
    NVGcontext *vg;

    if (r->owner) {
	TkWlMakeContextCurrent(r->owner);
    }
    vg = nvgCreateGLES3(flags);
    if (vg == NULL && flags != 0) {
	vg = nvgCreateGLES3(0);
    }
    if (vg == NULL) {
	return 0;
    }
    r->data = vg;
    r->deviceData = ckalloc(sizeof(GLRenderer));
    memset(r->deviceData, 0, sizeof(GLRenderer));
    return 1;
}

static void
GLFreeRenderer(
    TkWlRenderer *r)
{
    GLRenderer *g = (GLRenderer *) r->deviceData;

    if (g) {
	if (g->scratchFbo) {
	    glDeleteFramebuffers(1, &g->scratchFbo);
	}
	if (g->scratchTex) {
	    glDeleteTextures(1, &g->scratchTex);
	}
	if (g->clipProgram) {
	    glDeleteProgram(g->clipProgram);
	    glDeleteVertexArrays(1, &g->clipVAO);
	    glDeleteBuffers(1, &g->clipVBO);
	}
	ckfree(g);
    }
    if (r->data) {
	nvgDeleteGLES3(VG(r));
    }
    if (allTargetsInit) {
	Tcl_HashEntry *hPtr;
	Tcl_HashSearch search;

	for (hPtr = Tcl_FirstHashEntry(&allTargets, &search); hPtr != NULL;
		hPtr = Tcl_NextHashEntry(&search)) {
	    TkWlTarget *t = (TkWlTarget *) Tcl_GetHashKey(&allTargets, hPtr);

	    if (t->r == r) {
		t->r = NULL;
	    }
	}
    }
}

/*
 *----------------------------------------------------------------------
 *
 * GLCreateTarget, GLDeleteTarget --
 *
 *	Make a framebuffer object of the size of the target, and free it.
 *	The creation keeps the framebuffer that was bound before it: a
 *	pixmap can be made before any window draws, and then nothing binds
 *	the framebuffer of a window again.
 *
 *	The objects of a target belong to the context of the renderer that
 *	made it (t->r), so the delete makes that context current.  When
 *	that renderer is gone (GLFreeRenderer clears t->r), its context
 *	deleted the objects, and only the memory is freed.
 *
 *----------------------------------------------------------------------
 */

static TkWlTarget *
GLCreateTarget(
    TkWlRenderer *r,
    int width,
    int height)
{
    NVGLUframebuffer *fb;
    TkWlTarget *t;
    GLint prevFbo = 0;

    if (r->owner) {
	TkWlMakeContextCurrent(r->owner);
    }
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    fb = nvgluCreateFramebuffer(VG(r), width, height, 0);
    if (fb == NULL) {
	glBindFramebuffer(GL_FRAMEBUFFER, (GLuint) prevFbo);
	return NULL;
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
	nvgluDeleteFramebuffer(fb);
	glBindFramebuffer(GL_FRAMEBUFFER, (GLuint) prevFbo);
	return NULL;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint) prevFbo);
    t = (TkWlTarget *) ckalloc(sizeof(TkWlTarget));
    t->r = r;
    t->width = width;
    t->height = height;
    t->data = fb;
    if (!allTargetsInit) {
	Tcl_InitHashTable(&allTargets, TCL_ONE_WORD_KEYS);
	allTargetsInit = 1;
    }
    Tcl_CreateHashEntry(&allTargets, (char *) t, NULL);
    return t;
}

static void
GLDeleteTarget(
    TkWlRenderer *r,
    TkWlTarget *t)
{
    NVGLUframebuffer *fb;

    if (t == NULL) {
	return;
    }
    if (allTargetsInit) {
	Tcl_HashEntry *hPtr = Tcl_FindHashEntry(&allTargets, (char *) t);

	if (hPtr) {
	    Tcl_DeleteHashEntry(hPtr);
	}
    }
    fb = FB(t);
    if (fb) {
	if (t->r && t->r->owner) {
	    /*
	     * The objects belong to the context of the renderer that made
	     * them, which can be another renderer than r.
	     */
	    TkWlMakeContextCurrent(t->r->owner);
	    nvgluDeleteFramebuffer(fb);
	} else {
	    /*
	     * The renderer is gone, and its context and NanoVG context
	     * deleted the objects.  Or it has no window to make its
	     * context current: its objects go when the context goes.
	     */
	    free(fb);
	}
    }
    ckfree(t);
}

/*
 *----------------------------------------------------------------------
 *
 * GLBindTarget --
 *
 *	Make the context of the renderer current, and bind a target for
 *	the next frame, with a viewport of its size.  NULL binds the
 *	default framebuffer.
 *
 * Results:
 *	1 if the framebuffer is complete, else 0.
 *
 *----------------------------------------------------------------------
 */

static int
GLBindTarget(
    TkWlRenderer *r,
    TkWlTarget *t)
{
    if (r->owner) {
	TkWlMakeContextCurrent(r->owner);
    }
    if (t == NULL) {
	nvgluBindFramebuffer(NULL);
	return 1;
    }
    nvgluBindFramebuffer(FB(t));
    glViewport(0, 0, t->width, t->height);

    /*
     * NanoVG needs the stencil at 0 before each draw.  With the NVIDIA
     * driver it was not always 0 (a new renderbuffer, or after other
     * draws), and the strokes and concave fills were lost.  A clear of
     * the stencil is cheap on a GPU.
     */

    glDisable(GL_SCISSOR_TEST);
    glStencilMask(0xff);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

/*
 *----------------------------------------------------------------------
 *
 * GLClearTarget --
 *
 *	Fill a target with a color.  A new framebuffer holds raw GPU
 *	memory, which is visible noise until something draws over it.
 *
 *----------------------------------------------------------------------
 */

static void
GLClearTarget(
    TkWlRenderer *r,
    TkWlTarget *t,
    TkWlColor c)
{
    GLboolean scissor;

    GLBindTarget(r, t);
    scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (scissor) {
	glDisable(GL_SCISSOR_TEST);
    }
    glClearColor(c.r, c.g, c.b, c.a);
    glClear(GL_COLOR_BUFFER_BIT);
    if (scissor) {
	glEnable(GL_SCISSOR_TEST);
    }
    nvgluBindFramebuffer(NULL);
}

/*
 *----------------------------------------------------------------------
 *
 * GLCopyTarget --
 *
 *	Copy a rectangle of pixels from one target to another, or within
 *	one target.  A blit with overlapping source and destination
 *	rectangles is undefined in GL, and for a scroll they overlap, so a
 *	copy within one target goes through a scratch texture of the
 *	renderer.
 *
 *----------------------------------------------------------------------
 */

static void
GLCopyTarget(
    TkWlRenderer *r,
    TkWlTarget *src,
    int sx, int sy,
    int w, int h,
    TkWlTarget *dst,
    int dx, int dy)
{
    GLuint srcFbo = FB(src)->fbo, dstFbo = FB(dst)->fbo;
    int sy0 = src->height - (sy + h), dy0 = dst->height - (dy + h);

    if (w <= 0 || h <= 0) {
	return;
    }
    if (r->owner) {
	TkWlMakeContextCurrent(r->owner);
    }
    if (src == dst) {
	GLRenderer *g = (GLRenderer *) r->deviceData;

	if (g->scratchFbo == 0 || g->scratchW < w || g->scratchH < h) {
	    if (g->scratchFbo) {
		glDeleteFramebuffers(1, &g->scratchFbo);
		glDeleteTextures(1, &g->scratchTex);
	    }
	    glGenTextures(1, &g->scratchTex);
	    glBindTexture(GL_TEXTURE_2D, g->scratchTex);
	    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA,
		    GL_UNSIGNED_BYTE, NULL);
	    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	    glGenFramebuffers(1, &g->scratchFbo);
	    g->scratchW = w;
	    g->scratchH = h;
	} else {
	    glBindTexture(GL_TEXTURE_2D, g->scratchTex);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, g->scratchFbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
		GL_TEXTURE_2D, g->scratchTex, 0);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, g->scratchFbo);
	glBlitFramebuffer(sx, sy0, sx + w, sy0 + h, 0, 0, w, h,
		GL_COLOR_BUFFER_BIT, GL_NEAREST);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, g->scratchFbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
	glBlitFramebuffer(0, 0, w, h, dx, dy0, dx + w, dy0 + h,
		GL_COLOR_BUFFER_BIT, GL_NEAREST);
    } else {
	glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dstFbo);
	glBlitFramebuffer(sx, sy0, sx + w, sy0 + h, dx, dy0, dx + w, dy0 + h,
		GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/*
 *----------------------------------------------------------------------
 *
 * GLReadTarget --
 *
 *	Read a rectangle of a target as RGBA rows, from the top row down.
 *
 * Results:
 *	1 if the pixels were read, else 0.
 *
 *----------------------------------------------------------------------
 */

static int
GLReadTarget(
    TkWlRenderer *r,
    TkWlTarget *t,
    int x, int y,
    int w, int h,
    unsigned char *rgba)
{
    size_t stride = (size_t) w * 4;
    unsigned char *row;
    int j;

    if (w <= 0 || h <= 0 || FB(t) == NULL || FB(t)->fbo == 0) {
	return 0;
    }
    if (r->owner) {
	TkWlMakeContextCurrent(r->owner);
    }
    glFlush();
    nvgluBindFramebuffer(FB(t));
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, t->height - (y + h), w, h, GL_RGBA, GL_UNSIGNED_BYTE,
	    rgba);
    nvgluBindFramebuffer(NULL);

    /* GL gives the bottom row first. */
    row = (unsigned char *) ckalloc(stride);
    for (j = 0; j < h / 2; j++) {
	unsigned char *top = rgba + (size_t) j * stride;
	unsigned char *bottom = rgba + (size_t) (h - 1 - j) * stride;

	memcpy(row, top, stride);
	memcpy(top, bottom, stride);
	memcpy(bottom, row, stride);
    }
    ckfree(row);
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * GLImageFromTarget --
 *
 *	Copy a rectangle of a target into a new image of the renderer r,
 *	for XCopyArea.  The copy happens in the context of the source.  A
 *	fence makes the context of r wait for it.  The pixels of NanoVG
 *	have a premultiplied alpha.
 *
 * Results:
 *	The image, or 0.  Deleting the image deletes its texture.
 *
 *----------------------------------------------------------------------
 */

static int
GLImageFromTarget(
    TkWlRenderer *r,
    TkWlTarget *src,
    int x, int y,
    int w, int h)
{
    GLuint texture;
    GLsync sync;
    int image;

    if (w <= 0 || h <= 0 || FB(src) == NULL) {
	return 0;
    }
    if (src->r && src->r->owner) {
	TkWlMakeContextCurrent(src->r->owner);
    }
    nvgluBindFramebuffer(FB(src));
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glCopyTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, x, src->height - (y + h), w,
	    h, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    nvgluBindFramebuffer(NULL);
    sync = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    if (r->owner) {
	TkWlMakeContextCurrent(r->owner);
    }
    glWaitSync(sync, 0, GL_TIMEOUT_IGNORED);
    glDeleteSync(sync);
    image = nvglCreateImageFromHandleGLES3(VG(r), texture, w, h,
	    NVG_IMAGE_FLIPY | NVG_IMAGE_PREMULTIPLIED);
    if (image <= 0) {
	glDeleteTextures(1, &texture);
	return 0;
    }
    return image;
}

/*
 *----------------------------------------------------------------------
 *
 * GLClipMask --
 *
 *	Draw the clip mask of the next frame into the depth buffer of a
 *	target, and turn on the depth test.  The depth of each pixel inside
 *	a rectangle becomes 0.25, and of each other pixel 0.5.  NanoVG
 *	draws at depth 0.5, so with the test GL_LEQUAL it draws only
 *	outside the rectangles.
 *
 *----------------------------------------------------------------------
 */

static const char *clipVertexShader =
    "#version 300 es\n"
    "layout (location = 0) in vec2 aPos;\n"
    "uniform vec2 fbSize;\n"
    "void main() {\n"
    "   gl_Position = vec4((aPos.x / fbSize.x) * 2.0 - 1.0, \n"
    "                      1.0 - (aPos.y / fbSize.y) * 2.0, -0.5, 1.0);\n"
    "}\n";

static const char *clipFragmentShader =
    "#version 300 es\n"
    "precision highp float;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
	"fragColor = vec4((0.0, 0.0, 0.0, 0.0));\n"
    "}\n";

static void
CreateClipProgram(
    GLRenderer *g)
{
    GLuint vs = glCreateShader(GL_VERTEX_SHADER);
    GLuint fs = glCreateShader(GL_FRAGMENT_SHADER);

    glShaderSource(vs, 1, &clipVertexShader, NULL);
    glCompileShader(vs);
    glShaderSource(fs, 1, &clipFragmentShader, NULL);
    glCompileShader(fs);
    g->clipProgram = glCreateProgram();
    glAttachShader(g->clipProgram, vs);
    glAttachShader(g->clipProgram, fs);
    glLinkProgram(g->clipProgram);
    glDetachShader(g->clipProgram, vs);
    glDeleteShader(vs);
    glDetachShader(g->clipProgram, fs);
    glDeleteShader(fs);
    g->fbSizeUniform = glGetUniformLocation(g->clipProgram, "fbSize");
    glGenVertexArrays(1, &g->clipVAO);
    glGenBuffers(1, &g->clipVBO);
    glBindVertexArray(g->clipVAO);
    glBindBuffer(GL_ARRAY_BUFFER, g->clipVBO);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), 0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

static void
GLClipMask(
    TkWlRenderer *r,
    TkWlTarget *t,
    const TkWlRect *rects,
    int count)
{
    GLRenderer *g = (GLRenderer *) r->deviceData;
    float *v;
    int i, n = 0;

    GLBindTarget(r, t);
    if (g->clipProgram == 0) {
	CreateClipProgram(g);
    }

    /* Two triangles for each rectangle. */
    v = (float *) ckalloc(sizeof(float) * 12 * (count > 0 ? count : 1));
    for (i = 0; i < count; i++) {
	float x0 = rects[i].x, x1 = rects[i].x + rects[i].w;
	float y0 = rects[i].y, y1 = rects[i].y + rects[i].h;

	v[n++] = x0; v[n++] = y0;
	v[n++] = x1; v[n++] = y0;
	v[n++] = x0; v[n++] = y1;
	v[n++] = x0; v[n++] = y1;
	v[n++] = x1; v[n++] = y0;
	v[n++] = x1; v[n++] = y1;
    }
    glBindBuffer(GL_ARRAY_BUFFER, g->clipVBO);
    glBufferData(GL_ARRAY_BUFFER, n * sizeof(float), v, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    ckfree(v);

    /*
     * Clear all depths to 0.5 even with no rectangle: the buffer has the
     * mask of the last draw.
     */
    glDepthMask(GL_TRUE);
    glClearDepthf(0.5f);
    glClear(GL_DEPTH_BUFFER_BIT);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glUseProgram(g->clipProgram);
    glUniform2f(g->fbSizeUniform, (float) t->width, (float) t->height);
    glBindVertexArray(g->clipVAO);
    glDrawArrays(GL_TRIANGLES, 0, 6 * count);
    glBindVertexArray(0);
    glUseProgram(0);
    glDepthMask(GL_FALSE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
}

/*
 *----------------------------------------------------------------------
 *
 * GLPresent --
 *
 *	Put a target on the screen: blit it to the back buffer of the
 *	window, ask for a frame callback, and swap.  The swap tells the
 *	compositor which parts of the window changed, with
 *	eglSwapBuffersWithDamageKHR (or the EXT form) if EGL has it.  The
 *	back buffer has the full target, so the damage only limits what the
 *	compositor draws again.  With no damage, or with no such EGL
 *	function, the whole window is damaged.
 *
 *	If the environment variable TK_WAYLAND_DEBUG_DAMAGE is set, each
 *	swap writes one line to stderr: the framebuffer size and the
 *	rectangles given to EGL (origin at the bottom left), or "full" and
 *	the reason for a swap of the whole window.  The first swap also
 *	writes the EGL vendor, version, and extensions.  The test file
 *	waylandDamage.test reads these lines.
 *
 * Results:
 *	1 if the target was presented, else 0.
 *
 *----------------------------------------------------------------------
 */

static int
GLPresent(
    TkWlRenderer *r,
    TkWlWindow *win,
    TkWlTarget *t,
    const TkWlRect *damage,
    int count)
{
    static PFNEGLSWAPBUFFERSWITHDAMAGEKHRPROC swapWithDamage = NULL;
    static int checked = 0;
    static int debug = 0;
    EGLSurface eglSurface;
    EGLint rects[4 * TKWL_MAX_DAMAGE];
    int fbW = 0, fbH = 0, i;

    (void) r;
    if (FB(t) == NULL || FB(t)->fbo == 0 || win->output == NULL) {
	return 0;
    }
    TkWlMakeContextCurrent(win);
    TkWlGetFramebufferSize(win, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) {
	return 0;
    }
    glFlush();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, FB(t)->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if (glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)
	    != GL_FRAMEBUFFER_COMPLETE) {
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	return 0;
    }
    glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, fbW, fbH, GL_COLOR_BUFFER_BIT,
	    GL_NEAREST);
    glFlush();
    TkWlRequestFrame(win);

    eglSurface = OUTPUT(win)->eglSurface;
    if (!checked) {
	const char *extensions = eglQueryString(eglDpy, EGL_EXTENSIONS);

	checked = 1;
	debug = (getenv("TK_WAYLAND_DEBUG_DAMAGE") != NULL);
	if (extensions
		&& strstr(extensions, "EGL_KHR_swap_buffers_with_damage")) {
	    swapWithDamage = (PFNEGLSWAPBUFFERSWITHDAMAGEKHRPROC)
		    eglGetProcAddress("eglSwapBuffersWithDamageKHR");
	} else if (extensions
		&& strstr(extensions, "EGL_EXT_swap_buffers_with_damage")) {
	    swapWithDamage = (PFNEGLSWAPBUFFERSWITHDAMAGEKHRPROC)
		    eglGetProcAddress("eglSwapBuffersWithDamageEXT");
	}
	if (debug) {
	    const char *vendor = eglQueryString(eglDpy, EGL_VENDOR);
	    const char *version = eglQueryString(eglDpy, EGL_VERSION);

	    fprintf(stderr, "tkWaylandDamage: EGL %s %s, extensions: %s\n",
		    vendor ? vendor : "?", version ? version : "?",
		    extensions ? extensions : "?");
	}
    }
    if (!swapWithDamage || count <= 0 || eglSurface == EGL_NO_SURFACE) {
	if (debug) {
	    fprintf(stderr, "tkWaylandDamage: %dx%d full %s\n", fbW, fbH,
		    !swapWithDamage ? "noextension"
		    : eglSurface == EGL_NO_SURFACE ? "nosurface" : "nodamage");
	}
	TkWlSwapBuffers(win);
	return 1;
    }
    if (count > TKWL_MAX_DAMAGE) {
	count = TKWL_MAX_DAMAGE;
    }
    for (i = 0; i < count; i++) {
	rects[4 * i] = (EGLint) damage[i].x;
	rects[4 * i + 1] = fbH - (EGLint) (damage[i].y + damage[i].h);
	rects[4 * i + 2] = (EGLint) damage[i].w;
	rects[4 * i + 3] = (EGLint) damage[i].h;
    }
    if (debug) {
	fprintf(stderr, "tkWaylandDamage: %dx%d", fbW, fbH);
	for (i = 0; i < count; i++) {
	    fprintf(stderr, " %d,%d,%d,%d", rects[4 * i], rects[4 * i + 1],
		    rects[4 * i + 2], rects[4 * i + 3]);
	}
	fprintf(stderr, "\n");
    }
    if (swapWithDamage(eglDpy, eglSurface, rects, count)) {
	TkWlNoteCommit(win);
    } else {
	if (debug) {
	    fprintf(stderr, "tkWaylandDamage: %dx%d full failed\n", fbW, fbH);
	}
	TkWlSwapBuffers(win);
    }
    return 1;
}

const TkWlDevice tkWlGLDevice = {
    .name = "gl",
    .prepare = GLPrepare,
    .init = GLInit,
    .terminate = GLTerminate,
    .attachWindow = GLAttachWindow,
    .detachWindow = GLDetachWindow,
    .resizeWindow = GLResizeWindow,
    .makeCurrent = GLMakeCurrent,
    .swapWindow = GLSwapWindow,
    .initRenderer = GLInitRenderer,
    .freeRenderer = GLFreeRenderer,
    .createTarget = GLCreateTarget,
    .deleteTarget = GLDeleteTarget,
    .bindTarget = GLBindTarget,
    .clearTarget = GLClearTarget,
    .copyTarget = GLCopyTarget,
    .readTarget = GLReadTarget,
    .imageFromTarget = GLImageFromTarget,
    .clipMask = GLClipMask,
    .present = GLPresent
};

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
