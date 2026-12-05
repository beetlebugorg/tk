/*
 * tkWaylandInit.c --
 *
 *   Wayland-specific interpreter initialization: context
 *   management, window mapping, drawing context lifecycle, color
 *   conversion, and platform init/cleanup. libwayland-client, NanoVG and libdecor
 *   provide the native platform on which Tk's widget set and event loop
 *   are deployed.
 *
 *
 * Copyright © 1995-1997 Sun Microsystems, Inc.
 * Copyright © 2026  Kevin Walzer
 * Copyright © 2026  Marc Culler
 *
 * See the file "license.terms" for information on usage and redistribution of
 * this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

/* Debugging.
#define DEBUG_CHANNEL stdout
#define DEBUG_LABEL "init"
*/

#define GL_GLEXT_PROTOTYPES
#define NANOVG_GLES3_IMPLEMENTATION

#include "tkInt.h"
#include "tkWaylandInt.h"
#include <EGL/eglext.h>
#include <wayland-egl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * TKWL_EARLY_EXPOSE_QUEUED is set the first time TkWaylandBeginDraw queues
 * an early Expose for a window that has never been focused, so that the
 * request is made only once.  It belongs next to the other TKWL_* flags in
 * tkWaylandInt.h; this fallback definition uses a high bit so it cannot
 * collide with them.
 */
#ifndef TKWL_EARLY_EXPOSE_QUEUED
#define TKWL_EARLY_EXPOSE_QUEUED (1 << 30)
#endif

/*
 *----------------------------------------------------------------------
 *
 * Module-level state
 *
 *----------------------------------------------------------------------
 */

/*
 * Wayland requires all initialization and event polling to be done
 * on the main thread.
 */

static int wlIsInitialized = 0;
int shutdownInProgress = 0;

/*
 * Wayland app_id to apply to newly created toplevels - see
 * TkWaylandSetAppId / TkWaylandSyncAppId further down.
 */
static char *waylandAppId = NULL;
MODULE_SCOPE void TkWaylandSetAppId(const char *appId);
static void TkWaylandSyncAppId(Tcl_Interp *interp);


/*
 * Global Wayland objects - defined here and shared with other modules.
 */
struct wl_display *waylandDisplay = NULL;


/*
 * Font data and functions for popup rendering - shared with tkWaylandPopup.c
 */
size_t sans_size = 0, bold_size = 0, mono_size = 0;
unsigned char *sans_data = NULL, *bold_data = NULL, *mono_data = NULL;

static unsigned char* readFont(
    const char* fontPath,
    size_t* size)
{
    size_t fileSize;
    FILE* file = fopen(fontPath, "rb");
    if (!file) {
        DEBUG_LOG("Could not open font file %s", fontPath);
        return NULL;
    }
    fseek(file, 0, SEEK_END);
    fileSize = ftell(file);
    fseek(file, 0, SEEK_SET);
    unsigned char* buffer = malloc(fileSize);
    if (!buffer) {
        fclose(file);
        Tcl_Panic("Could not allocate memory for font data.");
    }
    if (fileSize != fread(buffer, 1, fileSize, file)) {
	Tcl_Panic("Read failed on font file");
    }
    fclose(file);
    *size = fileSize;
    return buffer;
}

static void freeFonts()
{
    if (sans_data) {
        free(sans_data);
        sans_data = NULL;
        sans_size = 0;
    }
    if (bold_data) {
        free(bold_data);
        bold_data = NULL;
        bold_size = 0;
    }
    if (mono_data) {
        free(mono_data);
        mono_data = NULL;
        mono_size = 0;
    }
}

/*
 * The wlWindow for the root window.
 */

TkWlWindow *mainWlWindow;

/* Quick GL test .*/
#if 0
static void GLtest(TkWlWindow *window) {
    int fbWidth = 0, fbHeight = 0;
    TkWlGetWindowSize(window, &fbWidth, &fbHeight);
    TkWlMakeContextCurrent(window);
    glViewport(0, 0, fbWidth, fbHeight); // Your expected new size
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    // Disable any potential state traps
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);

    // Draw a solid color screen-filling triangle
    glBegin(GL_TRIANGLES);
    glColor3f(1.0f, 0.0f, 0.0f); // Bright Red
    glVertex2f(-1.0f, -1.0f);    // Bottom-Left
    glVertex2f( 3.0f, -1.0f);    // Far Bottom-Right (extends past screen)
    glVertex2f(-1.0f,  3.0f);    // Far Top-Left (extends past screen)
    glEnd();
}
#endif

/*
 *----------------------------------------------------------------------
 * Tk info per TkWlWindow - data and functions
 *----------------------------------------------------------------------
 */

TkWlInfo* tkWlInfoList = NULL;

/*
 *----------------------------------------------------------------------
 *
 * createWlInfo --
 *
 *	Allocate and initialize a new TkWlInfo record, link it into
 *	the global tkWlInfoList, and create the associated NanoVG
 *	GLES3 context. Registers the bundled sans, sans-bold, and mono
 *	fonts with the newly created NanoVG context when their data is
 *	available.
 *
 *	On failure to create the NanoVG context, the given Wayland window
 *	is destroyed, the clipboard and the connection are torn down, and NULL is
 *	returned. The partially constructed record is left on the list
 *	in that case; callers must not treat a NULL return as a usable
 *	info pointer.
 *
 * Results:
 *	Returns a pointer to the newly created TkWlInfo record, or
 *	NULL if the NanoVG context could not be created.
 *
 * Side effects:
 *	Allocates memory via Tcl_Alloc, prepends the new record to the
 *	global tkWlInfoList, creates a NanoVG context, and registers
 *	fonts with that context. On failure, destroys the window.
 *
 *----------------------------------------------------------------------
 */

static TkWlInfo* createWlInfo(
    TkWlWindow* wlWindow,
    TkWindow* winPtr)
{
    TkWlInfo *infoPtr = Tcl_Alloc(sizeof(TkWlInfo));
    *infoPtr = (TkWlInfo) {
	.wlWindow = wlWindow,
	.winPtr = winPtr,
	.flags = TKWL_NEVER_FOCUSED,
	.nextPtr = tkWlInfoList};
    tkWlInfoList = infoPtr;

    infoPtr->vg = nvgCreateGLES3(NVG_ANTIALIAS
				  | NVG_STENCIL_STROKES
				  | NVG_DEBUG);
    if (!infoPtr->vg) {
        DEBUG_LOG("createWlInfo: nvgCreateGLES3() failed");
        TkWlDestroyWindow(wlWindow);
        return NULL;
    }
    /* Guard: readFont() can return NULL; nvgCreateFontMem derefs immediately. */
    if (sans_data && sans_size > 0) {
        nvgCreateFontMem(infoPtr->vg, "sans", sans_data, (int)sans_size, 0);
    } else {
        DEBUG_LOG("createWlInfo: sans_data missing, skipping");
    }
    if (bold_data && bold_size > 0) {
        nvgCreateFontMem(infoPtr->vg, "sans-bold", bold_data, (int)bold_size, 0);
    } else {
        DEBUG_LOG("createWlInfo: bold_data missing, skipping");
    }
    if (mono_data && mono_size > 0) {
        nvgCreateFontMem(infoPtr->vg, "mono", mono_data, (int)mono_size, 0);
    } else {
        DEBUG_LOG("createWlInfo: mono_data missing, skipping");
    }
    return infoPtr;
}

/*
 *----------------------------------------------------------------------
 *
 * destroyWlInfo --
 *
 *	Locate the TkWlInfo record associated with the given Wayland
 *	window, unlink it from the global tkWlInfoList, detach it
 *	from the font registry, and release its NanoVG context and
 *	memory.
 *
 *	The GL context is made current before the NanoVG context is
 *	deleted, and the window user pointer is cleared. The font
 *	registry is notified via TkWaylandFontContextDestroyed() so
 *	that no stale references to the NVGcontext remain; otherwise
 *	subsequent windows would render without text.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Makes the GL context current, clears the window user pointer,
 *	unlinks and frees the info record, destroys the NanoVG context,
 *	and updates the font registry. Panics via Tcl_Panic if no record
 *	matches the given window.
 *
 *----------------------------------------------------------------------
 */

static void destroyWlInfo(
    TkWlWindow* wlWindow)
{
    DEBUG_LOG("destroyWlInfo");
    TkWlInfo* prev = NULL;
    TkWlInfo *infoPtr = tkWlInfoList;
    while(infoPtr) {
	if (infoPtr->wlWindow == wlWindow) {
	    if (infoPtr == tkWlInfoList) {
		tkWlInfoList = infoPtr->nextPtr;
	    } else {
		prev->nextPtr = infoPtr->nextPtr;
	    }
	    TkWlMakeContextCurrent(wlWindow);
	    TkWlSetWindowUserPointer(wlWindow, NULL);
	    /*
	     * Remove all references to this NVGcontext from the font
	     * registry.  Without this, windows will be rendered without text!
	     */
	    TkWaylandFontContextDestroyed(infoPtr->vg);
	    GL_DEBUG_LOG("destroyWlInfo: before destroying vg for %s\n",
		infoPtr->winPtr ? Tk_PathName(infoPtr->winPtr) : "<bootstrap>");
	    nvgDeleteGLES3(infoPtr->vg);
	    GL_DEBUG_LOG("destroyWlInfo: after destroying vg for %s\n",
		infoPtr->winPtr ? Tk_PathName(infoPtr->winPtr) : "<bootstrap>");
	    Tcl_Free(infoPtr);
	    return;
	}
	prev = infoPtr;
	infoPtr = infoPtr->nextPtr;
    }
    Tcl_Panic("destroyWlInfo received unknown window");
}

/*
 *----------------------------------------------------------------------
 *
 * getWlInfo --
 *
 *	Search the global tkWlInfoList for the record whose Wayland
 *	window matches the given window and return it.
 *
 * Results:
 *	Returns a pointer to the matching TkWlInfo record. Panics via
 *	Tcl_Panic if no record matches the given window.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

static TkWlInfo*
getWlInfo(
    TkWlWindow *wlWindow)
{
    for (TkWlInfo* infoPtr = tkWlInfoList;
	 infoPtr != NULL;
	 infoPtr = infoPtr->nextPtr) {
	if (infoPtr->wlWindow == wlWindow) {
	    return infoPtr;
	}
    }
    Tcl_Panic("getWlInfo received unknown window");
}

/*
 *----------------------------------------------------------------------
 * isWlWindowValid --
 *
 *   True if win is a non-NULL Wayland window that is still registered in
 *   the tkWlInfoList of live windows.  Callers use this to guard
 *   against acting on a TkWlWindow pointer that has already been
 *   destroyed or that never belonged to this interpreter; a stale
 *   pointer would otherwise be dereferenced or passed back into the Wayland client.
 *
 * Results:
 *   1 if win is non-NULL and present in tkWlInfoList, 0 otherwise.
 *
 * Side effects:
 *   None.
 *----------------------------------------------------------------------
 */

static int
isWlWindowValid(TkWlWindow *win)
{
    if (!win) return 0;
    for (TkWlInfo *p=tkWlInfoList; p; p=p->nextPtr)
	if (p->wlWindow==win) return 1;
    return 0;
}

/*
 *----------------------------------------------------------------------
 * IsUnmappedEmptyRoot --
 *
 *   True if the toplevel containing winPtr is the interpreter's main
 *   window, has no children, and has not been mapped yet.  Such a window
 *   is not drawn or presented (this avoids painting a root that is about
 *   to be withdrawn).  Once TkWmMapWindow has set TK_MAPPED, an empty
 *   root must be drawn and presented like any other toplevel; otherwise
 *   no buffer is ever committed after TkWlShowWindow and the compositor
 *   never displays it.
 *
 * Results:
 *   1 if window meets the specified condition, 0 otherwise.
 *
 * Side effects:
 *   None.
 *----------------------------------------------------------------------
 */

static int
IsUnmappedEmptyRoot(TkWindow *winPtr)
{
    TkWindow *top = winPtr;

    while (top && !Tk_IsTopLevel(top)) {
        top = top->parentPtr;
    }
    if (top == NULL || top->childList != NULL || (top->flags & TK_MAPPED)) {
        return 0;
    }
    return top->mainPtr && top == top->mainPtr->winPtr;
}

/*
 * ----------------------------------------------------------------------
 *
 * TkWaylandAddDamage --
 *
 *      Records that a rectangle of the backing store of a toplevel changed
 *      since the last swap.  The next swap tells the compositor that only
 *      these rectangles changed.  A rectangle inside one of the list is
 *      not added.  When the list is full, its rectangles are merged into
 *      their bounding box.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Adds a rectangle, in window coordinates, to infoPtr->damage.
 *
 * ----------------------------------------------------------------------
 */

void
TkWaylandAddDamage(
    TkWlInfo *infoPtr,
    int x, int y,
    int width, int height)
{
    XRectangle *r;
    int i, x0, y0, x1, y1;

    if (x < 0) {
	width += x;
	x = 0;
    }
    if (y < 0) {
	height += y;
	y = 0;
    }
    if (width <= 0 || height <= 0 || x > SHRT_MAX || y > SHRT_MAX) {
	return;
    }

    /*
     * Keep each box inside 0..SHRT_MAX, so that a merge of boxes (below)
     * also has a size that fits in the unsigned short of XRectangle.
     */
    if (width > SHRT_MAX - x) {
	width = SHRT_MAX - x;
    }
    if (height > SHRT_MAX - y) {
	height = SHRT_MAX - y;
    }
    if (width <= 0 || height <= 0) {
	return;
    }
    for (i = 0; i < infoPtr->damageCount; i++) {
	r = &infoPtr->damage[i];
	if (x >= r->x && y >= r->y && x + width <= r->x + r->width
		&& y + height <= r->y + r->height) {
	    return;
	}
    }
    if (infoPtr->damageCount == TKWL_MAX_DAMAGE) {
	r = infoPtr->damage;
	x0 = r[0].x;
	y0 = r[0].y;
	x1 = r[0].x + r[0].width;
	y1 = r[0].y + r[0].height;
	for (i = 1; i < TKWL_MAX_DAMAGE; i++) {
	    if (r[i].x < x0) x0 = r[i].x;
	    if (r[i].y < y0) y0 = r[i].y;
	    if (r[i].x + r[i].width > x1) x1 = r[i].x + r[i].width;
	    if (r[i].y + r[i].height > y1) y1 = r[i].y + r[i].height;
	}
	r[0].x = (short) x0;
	r[0].y = (short) y0;
	r[0].width = (unsigned short) (x1 - x0);
	r[0].height = (unsigned short) (y1 - y0);
	infoPtr->damageCount = 1;
    }
    r = &infoPtr->damage[infoPtr->damageCount++];
    r->x = (short) x;
    r->y = (short) y;
    r->width = (unsigned short) width;
    r->height = (unsigned short) height;
}

/*
 * ----------------------------------------------------------------------
 *
 * SwapBuffersWithDamage --
 *
 *      Swaps the buffers of a window, and tells the compositor which parts
 *      of the window changed, with eglSwapBuffersWithDamageKHR (or the EXT
 *      form) if EGL has it.  The back buffer has the full backing store, so
 *      the damage only limits what the compositor draws again.  With no
 *      recorded damage, or with no such EGL function, the whole window is
 *      damaged, as TkWlSwapBuffers does.
 *
 *      EGL rectangles are in framebuffer pixels, with the origin at the
 *      bottom left.
 *
 *      The context of the window must be current.  The EGL display and
 *      surface come from the current context, because TkWlGetEGLSurface
 *      gives EGL_NO_SURFACE for the window context on Wayland.
 *
 *      If the environment variable TK_WAYLAND_DEBUG_DAMAGE is set, each
 *      swap writes one line to stderr: the framebuffer size and the
 *      rectangles given to EGL, or "full" and the reason for a swap of the
 *      whole window.  The first swap also writes the EGL vendor, version,
 *      and extensions.
 *      The test file waylandDamage.test reads these lines.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Presents the back buffer.
 *
 * ----------------------------------------------------------------------
 */

static void
SwapBuffersWithDamage(
    TkWlWindow *wlWindow,
    TkWlInfo *infoPtr,
    int fbW, int fbH)
{
    static PFNEGLSWAPBUFFERSWITHDAMAGEKHRPROC swapWithDamage = NULL;
    static int checked = 0;
    static int debug = 0;
    EGLDisplay eglDisplay = eglGetCurrentDisplay();
    EGLSurface eglSurface = eglGetCurrentSurface(EGL_DRAW);
    EGLint rects[4 * TKWL_MAX_DAMAGE];
    float scale;
    int i;

    if (!checked && eglDisplay != EGL_NO_DISPLAY) {
	const char *extensions = eglQueryString(eglDisplay, EGL_EXTENSIONS);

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
	    const char *vendor = eglQueryString(eglDisplay, EGL_VENDOR);
	    const char *version = eglQueryString(eglDisplay, EGL_VERSION);

	    fprintf(stderr, "tkWaylandDamage: EGL %s %s, extensions: %s\n",
		    vendor ? vendor : "?", version ? version : "?",
		    extensions ? extensions : "?");
	}
    }
    if (!swapWithDamage || infoPtr->damageCount <= 0
	    || eglSurface == EGL_NO_SURFACE || Tk_Width(infoPtr->winPtr) <= 0) {
	if (debug) {
	    fprintf(stderr, "tkWaylandDamage: %dx%d full %s\n", fbW, fbH,
		    !swapWithDamage ? "noextension"
		    : eglSurface == EGL_NO_SURFACE ? "nosurface" : "nodamage");
	}
	TkWlSwapBuffers(wlWindow);
	return;
    }
    scale = (float) fbW / Tk_Width(infoPtr->winPtr);
    for (i = 0; i < infoPtr->damageCount; i++) {
	XRectangle *r = &infoPtr->damage[i];
	int x0 = (int) floorf(r->x * scale);
	int y0 = (int) floorf(r->y * scale);
	int x1 = (int) ceilf((r->x + r->width) * scale);
	int y1 = (int) ceilf((r->y + r->height) * scale);

	if (x1 > fbW) x1 = fbW;
	if (y1 > fbH) y1 = fbH;
	rects[4 * i] = x0;
	rects[4 * i + 1] = fbH - y1;
	rects[4 * i + 2] = x1 > x0 ? x1 - x0 : 0;
	rects[4 * i + 3] = y1 > y0 ? y1 - y0 : 0;
    }
    if (debug) {
	fprintf(stderr, "tkWaylandDamage: %dx%d", fbW, fbH);
	for (i = 0; i < infoPtr->damageCount; i++) {
	    fprintf(stderr, " %d,%d,%d,%d", rects[4 * i], rects[4 * i + 1],
		    rects[4 * i + 2], rects[4 * i + 3]);
	}
	fprintf(stderr, "\n");
    }
    if (swapWithDamage(eglDisplay, eglSurface, rects,
	    infoPtr->damageCount)) {
	TkWlNoteCommit(wlWindow);
    } else {
	if (debug) {
	    fprintf(stderr, "tkWaylandDamage: %dx%d full failed\n", fbW, fbH);
	}
	TkWlSwapBuffers(wlWindow);
    }
}

/*
 * ----------------------------------------------------------------------
 *
 * renderFBO --
 *
 *      This static function is called to draw the current contents of the
 *      backing store framebuffer of a wlWindow on the screen.  It uses the
 *      glBlitFramebuffer to blit the framebuffer to the back buffer in the
 *      window's OpenGL context and then calls TkWlSwapBuffers to swap the
 *      back buffer to the screen.  The backing store FBO is left unchanged
 *      for subsequent drawing functions to modify.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      The current state of the window's backing store framebuffer
 *      is rendered on the screen.
 * ----------------------------------------------------------------------
 */

static int renderFBO(
    TkWlWindow *wlWindow,
    int force)			/* Swap even if the last swap was recent. */
{
    if (shutdownInProgress) return 1;
    if (!wlWindow) return 1;
    if (!isWlWindowValid(wlWindow)) return 1;
    if (TkWlWindowShouldClose(wlWindow)) return 1;
    if (!TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_VISIBLE)) return 1;
    if (TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_ICONIFIED)) return 1;
    TkWlInfo *infoPtr = TkWlGetWindowUserPointer(wlWindow);
    if (!infoPtr || !infoPtr->winPtr || !infoPtr->winPtr->privatePtr) return 1;
    NVGLUframebuffer *fb = infoPtr->winPtr->privatePtr->fb;
    if (!fb || fb->fbo==0) return 1;
    if (IsUnmappedEmptyRoot(infoPtr->winPtr)) return 1;

    /*
     * Present at most one frame for each frame callback of the
     * compositor.  The caller keeps NEEDS_DISPLAY, and the redraws until
     * the callback add up in the backing store and in the damage.
     */
    if (!force && TkWlFramePending(wlWindow)) return 0;
    int fbW,fbH; TkWlMakeContextCurrent(wlWindow); TkWlGetFramebufferSize(wlWindow,&fbW,&fbH);
    if (fbW<=0||fbH<=0) return 1;
    glFlush();
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fb->fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if (glCheckFramebufferStatus(GL_READ_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) { glBindFramebuffer(GL_FRAMEBUFFER,0); return 1; }
    glBlitFramebuffer(0,0,fbW,fbH,0,0,fbW,fbH,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    glFlush();
    if (!isWlWindowValid(wlWindow)) return 1;
    if (!TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_VISIBLE)) return 1;
    if (force || fbW != infoPtr->presentWidth
	    || fbH != infoPtr->presentHeight) {
	infoPtr->damageCount = 0;
    }
    TkWlRequestFrame(wlWindow);
    SwapBuffersWithDamage(wlWindow, infoPtr, fbW, fbH);
    infoPtr->damageCount = 0;
    infoPtr->presentWidth = fbW;
    infoPtr->presentHeight = fbH;
    return 1;
}


/*
 *----------------------------------------------------------------------
 *
 * Tk_ClipDrawableToRect --
 *
 *      There are a number of places in the generic Tk code where a complex
 *      drawing operation is "double-buffered" copying a rectangle in
 *      a window to a pixmap, drawing into the pixmap, and then copying
 *      the pixmap back onto the original screen rectangle.  Platforms
 *      such macOS and Wayland, for which drawing to a window is already
 *      double-buffered, can opt out of this behavior by defining
 *      NO_DOUBLE_BUFFERING.  The alternative code first calls this
 *      function with arguments describing the rectangle, then draws
 *      directly to the screen (i.e. to the backing store for the window)
 *      and then calls this function again with an infinite rectangle
 *      having width and height -1.
 *
 *      To make this work correctly in this port we avoid calling
 *      TkWlSwapBuffers between the two calls.  In the second call
 *      we blit the rectange from our backing store framebuffer and
 *      the call TkWlSwapBuffers.  We don't bother clipping the
 *      drawing operations.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Calls to TkWlSwapBuffers are blocked when a finite rectangle
 *      is passed, and when an infinite rectangle is passed the original
 *      rectangle is blitted to the backing store framebuffer and
 *      TkWlSwapBuffers is called.
 *
 *----------------------------------------------------------------------
 */

void
Tk_ClipDrawableToRect(
    TCL_UNUSED(Display *),
    Drawable drawable,
    int x, int y,
    int width, int height)
{
    if (TkWaylandDrawableIsPixmap(drawable)) {
	/* No-op for pixmaps. */
	return;
    }
    TkWlWindow *wlWindow = TkWaylandGetWlWindowFromDrawable(drawable);
    if (!wlWindow) {
        DEBUG_LOG("Tk_ClipDrawableToRect: no wlWindow for drawable");
        return;
    }
    TkWlInfo *wlInfoPtr = TkWlGetWindowUserPointer(wlWindow);
    if (!wlInfoPtr) {
        DEBUG_LOG("Tk_ClipDrawableToRect: no infoPtr");
        return;
    }
    TkWindow *winPtr = TkWaylandTkWindowFromDrawable(drawable);
    if (!winPtr) {
        DEBUG_LOG("Tk_ClipDrawableToRect: no winPtr");
        return;
    }
    if (!winPtr->privatePtr) {
        DEBUG_LOG("Tk_ClipDrawableToRect: no privatePtr for %s", Tk_PathName(winPtr));
        return;
    }
    /*
     * The backing-store framebuffer lives on the TOPLEVEL's privatePtr,
     * not on each individual child widget's -- only InitializeWlWindow
     * (called for toplevels) ever populates ->fb.  A non-toplevel widget
     * such as a Text widget always has privatePtr->fb == NULL, so
     * checking winPtr->privatePtr->fb directly made every clip Begin/End
     * call for a child widget fall into the "not ready" branch below.
     * Walk up to the toplevel here so he readiness check
     * matches where ->fb actually lives.
     */
    TkWindow *toplevelPtr = winPtr;
    while (!Tk_IsTopLevel(toplevelPtr)) {
        toplevelPtr = toplevelPtr->parentPtr;
    }
    if (!toplevelPtr->privatePtr || !toplevelPtr->privatePtr->fb) {
        DEBUG_LOG("Tk_ClipDrawableToRect: no fb for toplevel of %s - skipping",
                Tk_PathName(winPtr));
        /* Still clear/set flags to avoid stale DONT_SWAP state */
        if (width == -1 || height == -1) {
            wlInfoPtr->flags &= ~TKWL_DONT_SWAP;
            wlInfoPtr->flags &= ~TKWL_NEEDS_DISPLAY;
        }
        return;
    }
    DEBUG_LOG("Tk_ClipDrawableToRect: %s %dx%d+%d+%d",
	Tk_PathName(winPtr), width, height, x, y);

    if (width == -1 || height == -1) {
	DEBUG_LOG("Clearing clipRect for %s", Tk_PathName(winPtr));
	wlInfoPtr->flags &= ~TKWL_DONT_SWAP;
	wlInfoPtr->flags |= TKWL_NEEDS_DISPLAY;
	/* deferred to DisplayAllWindows */
    } else {
	DEBUG_LOG("Adding clipRect for %s", Tk_PathName(winPtr));
	if (winPtr == toplevelPtr) {
	    wlInfoPtr->flags |= TKWL_DONT_SWAP;
	    wlInfoPtr->flags &= ~TKWL_NEEDS_DISPLAY;
	}
    }
    winPtr->privatePtr->boundsRect = (clipRect) {
	.x = x, .y = y, .w = width, .h = height};
    winPtr->privatePtr->clipDirty = 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandPresentWindow --
 *
 *	Show the backing store framebuffer of a window at once, without
 *	throttling, e.g. to commit a new size.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Swaps the buffers of the window.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPresentWindow(
    TkWlWindow *wlWindow)
{
    TkWlInfo *infoPtr;

    if (!wlWindow || !isWlWindowValid(wlWindow)) {
	return;
    }
    infoPtr = (TkWlInfo *) TkWlGetWindowUserPointer(wlWindow);
    if (renderFBO(wlWindow, 1) && infoPtr) {
	infoPtr->flags &= ~TKWL_NEEDS_DISPLAY;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * PresentOverridePopup --
 *
 *	Copies the backing store of an override-redirect toplevel to its
 *	wl_subsurface popup (see the comment on override-redirect toplevels
 *	in tkWaylandWm.c).  The backing store is that of the toplevel's
 *	hidden Wayland window, and is read in that window's GL context, which
 *	owns the framebuffer object.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Commits a new buffer on the popup surface.
 *
 *----------------------------------------------------------------------
 */

static void
PresentOverridePopup(
    TkWlInfo *infoPtr)
{
    TkWindow *winPtr = infoPtr->winPtr;
    TkWaylandPopup *popup = TkWaylandWmGetOverridePopup(winPtr);
    TkWlWindow *wlWindow = infoPtr->wlWindow;
    NVGLUframebuffer *fb;
    unsigned char *pixels;
    int fbW = 0, fbH = 0;

    if (popup == NULL || shutdownInProgress
	    || (winPtr->flags & (TK_ALREADY_DEAD | TK_MAPPED)) != TK_MAPPED
	    || !winPtr->privatePtr || !isWlWindowValid(wlWindow)) {
	return;
    }
    fb = winPtr->privatePtr->fb;
    if (fb == NULL || fb->fbo == 0) {
	return;
    }
    TkWlMakeContextCurrent(wlWindow);
    TkWlGetFramebufferSize(wlWindow, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) {
	return;
    }
    pixels = (unsigned char *) malloc((size_t) fbW * fbH * 4);
    if (pixels == NULL) {
	return;
    }
    glFlush();
    glBindFramebuffer(GL_FRAMEBUFFER, fb->fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, fbW, fbH, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    TkWaylandPopupPresentPixels(popup, pixels, fbW, fbH);
    free(pixels);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandDisplayAllWindows --
 *
 *	Called by TkWaylandSetupProc to display any "dirty" windows whose
 *      backing store framebuffer has been changed by a display proc run by
 *      Tcl_DoOneEvent since the last call to the SetupProc.  The framebuffer
 *      is blitted to the GL back buffer and then the buffers are swapped.
 *      A window whose last frame callback is still to come waits for it
 *      (see renderFBO).
 *
 * Results:
 *	0: the caller need not call again on a timer.  The frame callbacks
 *	arrive on the socket of the connection.
 *
 * Side effects:
 *	Updates windows on the screen.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int
TkWaylandDisplayAllWindows()
{
    if (shutdownInProgress) return 0;
    if (tkWlInfoList==NULL) return 0;

    /*
     * Override-redirect toplevels are shown in subsurfaces, not by
     * swapping the buffers of their (hidden) Wayland window, so they are
     * presented first and skipped by the loops below.
     */
    for (TkWlInfo *p=tkWlInfoList; p; p=p->nextPtr) {
        if (!(p->flags & TKWL_NEEDS_DISPLAY) || !p->winPtr) continue;
        if (TkWaylandWmGetOverridePopup(p->winPtr) != NULL) {
            p->flags &= ~TKWL_NEEDS_DISPLAY;
            PresentOverridePopup(p);
        }
    }

    int anyMappable=0;
    for (TkWlInfo *p=tkWlInfoList; p; p=p->nextPtr) {
        if (!p->wlWindow) continue;
        if (TkWlWindowShouldClose(p->wlWindow)) continue;
        if (!p->winPtr || !p->winPtr->privatePtr || !p->winPtr->privatePtr->fb) continue;
        if (!TkWlGetWindowAttrib(p->wlWindow, TKWL_ATTR_VISIBLE)) continue;
        if (TkWlGetWindowAttrib(p->wlWindow, TKWL_ATTR_ICONIFIED)) continue;
        int w=0,h=0; TkWlGetFramebufferSize(p->wlWindow,&w,&h);
        if (w<=0||h<=0) continue;
        anyMappable=1; break;
    }
    if (!anyMappable) {
        for (TkWlInfo *p=tkWlInfoList; p; p=p->nextPtr) {
            if (!p->wlWindow) continue;
            if (!TkWlGetWindowAttrib(p->wlWindow, TKWL_ATTR_VISIBLE) || TkWlGetWindowAttrib(p->wlWindow, TKWL_ATTR_ICONIFIED)) {
                p->flags &= ~TKWL_NEEDS_DISPLAY;
            }
        }
        return 0;
    }
    for (TkWlInfo *infoPtr=tkWlInfoList; infoPtr; infoPtr=infoPtr->nextPtr) {
        if (!(infoPtr->flags & TKWL_NEEDS_DISPLAY)) continue;
        if (!infoPtr->winPtr || !infoPtr->winPtr->privatePtr || !infoPtr->winPtr->privatePtr->fb) { infoPtr->flags &= ~TKWL_NEEDS_DISPLAY; continue; }
        TkWlWindow *wlWindow=infoPtr->wlWindow;
        if (!wlWindow || TkWlWindowShouldClose(wlWindow)) { infoPtr->flags &= ~TKWL_NEEDS_DISPLAY; continue; }
        if (!TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_VISIBLE) || TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_ICONIFIED)) {
            if (wlWindow==mainWlWindow) infoPtr->flags &= ~TKWL_NEEDS_DISPLAY;
            continue;
        }
        int fbW=0,fbH=0; TkWlGetFramebufferSize(wlWindow,&fbW,&fbH);
        if (fbW<=0||fbH<=0) { infoPtr->flags &= ~TKWL_NEEDS_DISPLAY; continue; }
        if (infoPtr->winPtr && IsUnmappedEmptyRoot(infoPtr->winPtr)) {
            infoPtr->flags &= ~TKWL_NEEDS_DISPLAY;
            continue;
        }
        /*
         * While the frame callback of the last present is still to come,
         * keep NEEDS_DISPLAY.  The callback wakes the notifier, so there
         * is no need to retry on a timer.
         */
        if (renderFBO(wlWindow, 0)) {
            infoPtr->flags &= ~TKWL_NEEDS_DISPLAY;
        }
    }
    return 0;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandInitialize --
 *
 *  Connects to the compositor and binds the Wayland protocols.
 *  Creates a GFLWWindow to be used for the root window and its
 *  NanoVG context.
 *
 *  Takes the interpreter so it can derive a default Wayland app_id
 *  from argv0 (see TkWaylandSetAppId) before that root window is
 *  created - the only point at which the root window's app_id can be
 *  set, since a toplevel keeps a toplevel's app_id after
 *  creation. interp may be NULL (falls back to app_id "tk").
 *
 * Results:
 *	TCL_OK on success, TCL_ERROR on failure.
 *
 * Side effects:
 *	Connects to the compositor, creates a TkWlWindow for the root,
 *	and its NanoVG context.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int
TkWaylandInitialize(Tcl_Interp *interp)
{
    if (wlIsInitialized) return TCL_OK;

    if (!TkWlInit()) {
        DEBUG_LOG("TkWaylandInitialize: no Wayland compositor");
        return TCL_ERROR;
    }

    /*
     * Force the root window's Wayland app_id to "tk" so it matches the
     * installed tk.desktop basename.  This guarantees the compositor
     * associates the window with the desktop entry (and therefore with
     * Icon=) even when the binary is invoked as a versioned name such
     * as "wish9.1".  A later explicit [tk appname newName] is still
     * honored for subsequently created toplevels via TkWaylandSyncAppId.
     */
    TkWaylandSetAppId("tk");
    
	/* Display first, global assigned, then clipboard, then any window. */
	waylandDisplay = TkWlGetDisplay();
	if (!waylandDisplay) {
		DEBUG_LOG("TkWaylandInitialize: TkWlGetDisplay() failed");
		TkWlTerminate();
		return TCL_ERROR;
	}
	
	if (!TkWaylandClipboardEarlyInit()) {
		DEBUG_LOG("TkWaylandInitialize: clipboard early-init not ready");
		/* non-fatal: lazy path retries on first clipboard op */
	}

    /*
     * Create the bootstrap window invisible.  Showing it here (even
     * briefly) produces a visible flash of an empty / garbage frame on
     * many Wayland compositors before Tk has drawn anything.  A hidden
     * window is still sufficient to obtain a valid GLES context.
     */
    mainWlWindow = TkWlCreateWindow(200, 200, "Tk", waylandAppId, NULL);
    if (!mainWlWindow) {
        DEBUG_LOG("TkWaylandInitialize: failed to create root window");
        TkWaylandClipboardCleanup();
    TkWaylandTextInputCleanup();
        TkWlTerminate();
        return TCL_ERROR;
    }

    /*
     *  Make context current BEFORE any GL/EGL assumptions.
     */
    TkWlMakeContextCurrent(mainWlWindow);
    TkWlPollEvents();

    /*
     * Load fonts BEFORE bootstrap - createWlInfo dereferences sans_data
     */
    sans_data = readFont("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                         &sans_size);
    if (!sans_data) {
        sans_data = readFont("/usr/share/fonts/TTF/DejaVuSans.ttf", &sans_size);
    }
    if (!sans_data) {
        sans_data = readFont("/usr/share/fonts/dejavu/DejaVuSans.ttf", &sans_size);
    }
    bold_data = readFont("/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                         &bold_size);
    if (!bold_data) {
        bold_data = readFont("/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", &bold_size);
    }
    mono_data = readFont("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
                         &mono_size);
    if (!mono_data) {
        mono_data = readFont("/usr/share/fonts/TTF/DejaVuSansMono.ttf", &mono_size);
    }

    /*
     * Attach a real TkWlInfo (and therefore a working NVG context) to
     * the bootstrap window right away. winPtr is filled in once
     * the real Tk root window exists; TkWaylandCreateWindow() updates
     * it in place rather than creating a second NVG context.
     */
    {
        TkWlInfo *bootstrapInfo = createWlInfo(mainWlWindow, NULL);
        if (!bootstrapInfo) {
            DEBUG_LOG("TkWaylandInitialize: createWlInfo() failed for bootstrap window");
            return TCL_ERROR;
        }
        TkWlSetWindowUserPointer(mainWlWindow, bootstrapInfo);
    }

    /*
     * Now GL is guaranteed valid.
     */
    DEBUG_LOG("GL_VENDOR   = %s", glGetString(GL_VENDOR));
    DEBUG_LOG("GL_RENDERER = %s", glGetString(GL_RENDERER));
    DEBUG_LOG("GL_VERSION  = %s", glGetString(GL_VERSION));

    /*
     * Clear the default framebuffer so the first swap (when the window
     * is eventually mapped) presents a known blank colour rather than
     * uninitialised GPU memory.
     */
    glClearColor(0.831f, 0.815f, 0.784f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glFlush();

    /*
     * Popup system only needs:
     * - wl_display (from tkWaylandDisplay.c)
     * - current GL context (made current above)
     */
    TkWaylandPopupSetMainWindow(mainWlWindow);

    TkWlSwapInterval(0);

    wlIsInitialized = 1;
    shutdownInProgress = 0;

    Tcl_CreateExitHandler(TkWaylandShutdown, NULL);
    return TCL_OK;
}

/*
 *----------------------------------------------------------------------
 *
 * ForgetWlWindows --
 *
 *	Clears the Wayland window of winPtr and of its descendants.  The
 *	shutdown of the port calls it before it destroys the Wayland
 *	windows.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets privatePtr->wlWindow to NULL.
 *
 *----------------------------------------------------------------------
 */

static void
ForgetWlWindows(
    TkWindow *winPtr)
{
    TkWindow *childPtr;

    if (winPtr->privatePtr != NULL) {
	winPtr->privatePtr->wlWindow = NULL;
    }
    for (childPtr = winPtr->childList; childPtr != NULL;
	    childPtr = childPtr->nextPtr) {
	ForgetWlWindows(childPtr);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandShutdown --
 *
 *	Orderly cleanup of the Wayland resources on app shutdown.
 *	Now safely handles both exit command and root window closure.
 *
 * Results:
 *	the connection is closed.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandShutdown(TCL_UNUSED(void *))
{
    if (shutdownInProgress) return;
    shutdownInProgress = 1;

    if (!wlIsInitialized) {
        shutdownInProgress = 0;
        return;
    }

    /*
     * Remove the IBus file handler first so the event loop stops
     * delivering stale signals after windows begin to be destroyed.
     */
    extern sd_bus *ibus_bus;
    TkWaylandIbusFdClose();
    if (ibus_bus) {
        sd_bus_unref(ibus_bus);
        ibus_bus = NULL;
    }

    /*
     * Tk destroys its windows after this exit handler (TkFinalizeThread),
     * when the Wayland windows are gone.  The Tk windows forget them now.
     */
    {
	TkMainInfo *mainPtr;

	for (mainPtr = TkGetMainInfoList(); mainPtr != NULL;
		mainPtr = mainPtr->nextPtr) {
	    if (mainPtr->winPtr != NULL) {
		ForgetWlWindows(mainPtr->winPtr);
	    }
	}
    }

    /*
     * Destroy all NanoVG contexts BEFORE freeing font data.
     * nvgCreateFontMem does not copy the buffer, it keeps the pointer,
     * so freeing sans_data/bold_data/mono_data while vg is alive is
     * use-after-free.
     */
    {
        TkWlInfo *infoPtr = tkWlInfoList;
        while (infoPtr) {
            TkWlInfo *next = infoPtr->nextPtr;
            if (infoPtr->wlWindow) {
                TkWlMakeContextCurrent(infoPtr->wlWindow);
                TkWlSetWindowUserPointer(infoPtr->wlWindow, NULL);
                TkWaylandClearCallbacks(infoPtr->wlWindow);
                if (infoPtr->vg) {
                    TkWaylandFontContextDestroyed(infoPtr->vg);
                    nvgDeleteGLES3(infoPtr->vg);
                }
            }
            Tcl_Free(infoPtr);
            infoPtr = next;
        }
        tkWlInfoList = NULL;
    }

    TkWlMakeContextCurrent(NULL);
    mainWlWindow = NULL;

    /*
     * The clipboard owns Wayland proxies on the wl_display; they must
     * be destroyed before TkWlTerminate() closes the display.
     */
    TkWaylandClipboardCleanup();

    if (wlIsInitialized) {
        TkWlTerminate();
        wlIsInitialized = 0;
    }
    freeFonts();
    TkWaylandKeyCleanup();
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandCreateWindow --
 *
 *	Create a new Wayland window sharing the global GL context.
 *	Waits for the compositor's first configure event before returning
 *	so that BeginDraw always has valid dimensions.
 *
 * Results:
 *	Returns the TkWlWindow pointer on success, NULL on failure.
 *
 * Side effects:
 *	Creates a new Wayland window and its associated TkWlInfo.
 *
 *----------------------------------------------------------------------
 */


MODULE_SCOPE TkWlWindow *
TkWaylandCreateWindow(
    TkWindow   *winPtr,
    int         width,
    int         height,
    const char *title,
    Drawable   *drawableOut)
{
    DEBUG_LOG("TkWaylandCreateWindow");
    if (winPtr == NULL) {
        Tcl_Panic("TkWaylandCreateWindow called with null winPtr");
    }

    /* Don't create windows during shutdown. */
    if (shutdownInProgress) {
        return NULL;
    }
    if (!wlIsInitialized) {
        if (TkWaylandInitialize(winPtr->mainPtr->interp) != TCL_OK) {
            return NULL;
        }
    }

    if (width  <= 1) width  = 200;
    if (height <= 1) height = 200;

    TkWlWindow *wlWindow = NULL;

    TkWlInfo *mainInfoTmp = NULL;
    if (mainWlWindow) {
        mainInfoTmp = TkWlGetWindowUserPointer(mainWlWindow);
    }
    /*
     * Compare with mainPtr->winPtr, not Tk_MainWindow(): that sets an
     * error result when the application is not (or no longer) registered,
     * which would replace the error of a failed main window creation.
     */
    if (winPtr == winPtr->mainPtr->winPtr
        && mainWlWindow != NULL
        && mainInfoTmp && mainInfoTmp->winPtr
        && mainInfoTmp->winPtr->mainPtr == winPtr->mainPtr) {
        /*
         * Root window: ensure we have a GL ES context and that it is current.
         * If this is the first time, create mainWlWindow here.
         * Only reuse mainWlWindow when it belongs to the same TkMainInfo
         * (same interp). Child interps that load Tk get their own TkWlWindow.
         */
        if (mainWlWindow == NULL) {
            TkWaylandSyncAppId(winPtr->mainPtr->interp);
            mainWlWindow = TkWlCreateWindow(width, height,
                                            title ? title : "",
                                            waylandAppId, NULL);
            if (!mainWlWindow) {
                return NULL;
            }
        }

        wlWindow = mainWlWindow;


	   /* Make sure the root window's context is current and configured.
	    * Keep the window hidden; TkWmMapWindow is responsible for the
	    * first show so the user never sees an unpainted frame. */

	TkWlMakeContextCurrent(wlWindow);
        TkWlSwapInterval(0);
        TkWlSetWindowTitle(wlWindow, title ? title : "");
        TkWlHideWindow(wlWindow);
    } else {
        /*
         * A toplevel other than the root.
         * Share the GL context with the main window for efficient rendering.
         * Create hidden; visibility is controlled by TkWmMapWindow.
         */
        TkWaylandSyncAppId(winPtr->mainPtr->interp);
        wlWindow = TkWlCreateWindow(width, height, title ? title : "",
                                    waylandAppId, mainWlWindow);
        if (!wlWindow) {
            return NULL;
        }

        TkWlMakeContextCurrent(wlWindow);
        TkWlSwapInterval(0);
    }

    TkWlInfo *infoPtr = TkWlGetWindowUserPointer(wlWindow);
    if (infoPtr) {
        /*
         * wlWindow is the bootstrap mainWlWindow, which already has
         * a TkWlInfo (and NVG context) attached from
         * TkWaylandInitialize(). Just fill in winPtr now that the real
         * root TkWindow exists.
         */
        infoPtr->winPtr = winPtr;
    } else {
        infoPtr = createWlInfo(wlWindow, winPtr);
        TkWlSetWindowUserPointer(wlWindow, infoPtr);
    }
    DEBUG_LOG("nvgContext for %s is at %p",
            Tk_PathName(winPtr), infoPtr);

    TkWaylandSetupCallbacks(wlWindow);

    winPtr->privatePtr->wlWindow = wlWindow;
    winPtr->changes.width  = width;
    winPtr->changes.height = height;

    /* Set the initial pixel ratio for this window. */
    int fbWidth, fbHeight;
    float scale;
    TkWlGetWindowContentScale(wlWindow, &scale, NULL);
    DEBUG_LOG("Initial pixel ratio for %s is %f",
            Tk_PathName(winPtr), scale);

    /* Create a framebuffer for the backing store of the window. */
    TkWlMakeContextCurrent(wlWindow);
    TkWlGetFramebufferSize(wlWindow, &fbWidth, &fbHeight);
    winPtr->privatePtr->fb = nvgluCreateFramebuffer(infoPtr->vg,
                                                     fbWidth, fbHeight, 0);
    if (winPtr->privatePtr->fb == NULL) {
        DEBUG_LOG("Could not create NanoVG framebuffer");
        /* Clean up and fail - don't leave window with NULL fb to crash later */
        TkWaylandClearCallbacks(wlWindow);
        TkWlSetWindowUserPointer(wlWindow, NULL);
        /* destroyWlInfo will free vg */
        destroyWlInfo(wlWindow);
        if (wlWindow != mainWlWindow) {
            TkWlDestroyWindow(wlWindow);
        }
        return NULL;
    }

    DEBUG_LOG("Window %s has wlWindow %p and framebuffer %p",
            Tk_PathName(winPtr), wlWindow, winPtr->privatePtr->fb);

    nvgluBindFramebuffer(winPtr->privatePtr->fb);

    /* Check FBO completeness for now. */
    int status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        DEBUG_LOG("FBO is incomplete (status=0x%x)", status);
    } else {
        DEBUG_LOG("Window %s has a complete framebuffer @ %p",
                Tk_PathName(winPtr), winPtr->privatePtr->fb);

        /*
         * nvgluCreateFramebuffer does not clear the color attachment it
         * allocates -- it starts out as whatever the GPU driver happened
         * to hand back, which shows up as visible static/noise in any
         * region no widget's own draw call has painted yet (e.g. toplevel
         * area outside of packed widgets). Clear it once here so newly
         * created windows start from a known, blank state instead of
         * garbage.
         */
        glClearColor(0.831f, 0.815f, 0.784f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    /*
     * Also clear the default framebuffer and present it while the window
     * is still hidden.  When TkWmMapWindow later calls TkWlShowWindow the
     * compositor already has a clean buffer, so an empty root window no
     * longer flashes garbage / black on startup.
     */
    nvgluBindFramebuffer(NULL);
    glViewport(0, 0, fbWidth, fbHeight);
    glClearColor(0.831f, 0.815f, 0.784f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    TkWlSwapBuffers(wlWindow);

    if (drawableOut) {
        *drawableOut = TkWaylandDrawableForTkWindow(winPtr);
    }

    TkWaylandQueueExposeEvent(winPtr, 0, 0, width, height);

    return wlWindow;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandDestroyWindow --
 *
 *	Destroy a Wayland window and clean up associated resources.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Removes the window from the mapping list and destroys it.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandDestroyWindow(TkWlWindow *wlWindow)
{
    DEBUG_LOG("TkWaylandDestroyWindow");
    if (!wlWindow) {
	return;
    }
    if (shutdownInProgress) {
	return;
    }
    /* Drop cursor-module references before the handle goes stale. */
    TkWaylandCursorForgetWindow(wlWindow);
    destroyWlInfo(wlWindow);

    TkWlDestroyWindow(wlWindow);

    /*
     * The connection is not closed when the last main window is
     * destroyed: the process can create a new main window later (e.g. in
     * another interpreter).  TkWaylandShutdown runs as an exit handler.
     */
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandBeginDraw --
 *
 *	Prepares the NanoVG context for drawing. Uses the provided
 *      dcPtr to store context-specific state.
 *
 * Results:
 *	TCL_OK if drawing can proceed, TCL_ERROR otherwise.
 *
 * Side effects:
 *      Changes nvg and gl state.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int
TkWaylandBeginDraw(
		   Drawable drawable,
		   GC gc,
		   TkWaylandDrawingContext *dcPtr)
{
    if (TkWaylandDrawableIsPixmap(drawable)) {
	TkWaylandPixmap *pixmap = TkWaylandPixmapFromDrawable(drawable);
	if (!pixmap || !pixmap->wlWindow || !pixmap->fb || pixmap->fb->fbo==0) return TCL_ERROR;
	if (!isWlWindowValid(pixmap->wlWindow)) return TCL_ERROR;
	TkWlInfo *infoPtr = getWlInfo(pixmap->wlWindow);
	if (!infoPtr) return TCL_ERROR;
	DEBUG_LOG("BeginDraw: received pixmap %p", pixmap);

	dcPtr->vg = infoPtr->vg;
	dcPtr->r = TkWlNVGRenderer(dcPtr->vg);
	dcPtr->drawable = drawable;
	dcPtr->wlWindow = pixmap->wlWindow;
	dcPtr->width = pixmap->width;
	dcPtr->height = pixmap->height;
	dcPtr->offsetX = dcPtr->offsetY = 0;
	dcPtr->nestedFrame = 0;
	dcPtr->isPixmap = 1;
	dcPtr->pixmapFbo = pixmap->fb ? pixmap->fb->fbo : 0;
	dcPtr->winPtr = NULL;

	/*
	 * Bind the pixmap's FBO so reads (XGetImage) and the flush in
	 * TkWaylandEndDraw both target the off-screen surface.
	 */
	TkWlMakeContextCurrent(pixmap->wlWindow);
	nvgluBindFramebuffer(pixmap->fb);
	glViewport(0, 0, pixmap->width, pixmap->height);
	nvgResetTransform(dcPtr->vg);

	/*
	 * Use the real window content scale here, not a hardcoded 1.0.
	 * devicePxRatio determines the resolution at which a (font, size)
	 * pair gets baked into the shared glyph atlas the first time it's
	 * used, and fontstash does not re-bake at a different resolution
	 * later. If text is first drawn via a pixmap with scale 1.0 while
	 * real window draws use the display's actual content scale (e.g.
	 * 1.25/1.5/2.0 on HiDPI), that font's advances permanently disagree
	 * between the two, producing visible spacing drift wherever it's
	 * drawn to a window afterward.
	 */
	float pixmapScale;
	TkWlGetWindowContentScale(pixmap->wlWindow, &pixmapScale, NULL);
	nvgBeginFrame(dcPtr->vg, pixmap->width, pixmap->height, pixmapScale);
	TkWaylandApplyGC(dcPtr->vg, gc);
	return TCL_OK;
    }

    TkWindow *childPtr = TkWaylandTkWindowFromDrawable(drawable);
    TkWindow *winPtr = childPtr;
    float x = 0, y = 0;
    while (!Tk_IsTopLevel(winPtr)) {
        x += winPtr->changes.x;
	y += winPtr->changes.y;
	winPtr = winPtr->parentPtr;
    }
    DEBUG_LOG("BeginDraw: %s in toplevel %s with offset (%d, %d)",
	    Tk_PathName(childPtr), Tk_PathName(winPtr), (int)x, (int)y);

    /*
     * Now winPtr is the containing toplevel and the offsets of
     * the child are given by x and y.
     */
    if (!winPtr->privatePtr || !winPtr->privatePtr->wlWindow) return TCL_ERROR;
    if (winPtr->flags & TK_ALREADY_DEAD) return TCL_ERROR;
    TkWlWindow *wlWindow = winPtr->privatePtr->wlWindow;
    if (!isWlWindowValid(wlWindow)) return TCL_ERROR;
    int _bw,_bh; TkWlGetFramebufferSize(wlWindow,&_bw,&_bh);
    if (_bw<=0||_bh<=0) return TCL_ERROR;
    if (IsUnmappedEmptyRoot(winPtr)) return TCL_ERROR;
    TkWlInfo *infoPtr = getWlInfo(wlWindow);
    if (!infoPtr) return TCL_ERROR;
    if ((infoPtr->flags & TKWL_NEVER_FOCUSED)
	    && !(infoPtr->flags & TKWL_EARLY_EXPOSE_QUEUED)) {
	/*
	 * It may be too early to be drawing in this window.  It may not have
	 * a GL context yet.  Schedule a redraw.  Keep the single-shot guard
	 * but make it clearable by TkWmMapWindow (see ReExposeIdle) so that
	 * a toplevel that maps children after the first expose can still
	 * request a second early expose.
	 */
	infoPtr->flags |= TKWL_EARLY_EXPOSE_QUEUED;
	TkWaylandQueueExposeEvent(winPtr, 0, 0, Tk_Width(winPtr),
				  Tk_Height(winPtr));
        /* Also expose mapped children - fixes initial empty frame */
        for (TkWindow *c = winPtr->childList; c != NULL; c = c->nextPtr) {
            if (c->flags & TK_MAPPED) {
                TkWaylandQueueExposeEvent(c, 0, 0, Tk_Width(c), Tk_Height(c));
            }
        }
    }

    /* Set up the nanoVG drawing context for this nvgFrame. */
    dcPtr->vg = infoPtr->vg;
    dcPtr->r = TkWlNVGRenderer(dcPtr->vg);
    dcPtr->drawable = drawable;

    nvgResetTransform(dcPtr->vg);

    /*
     * Start a NanoVG frame for drawing on the backing store.
     * The width and height here should be the window dimensions,
     * not the framebuffer dimensions.
     */
    float scale;
    TkWlGetWindowContentScale(wlWindow, &scale, NULL);

    /* Check if the clipRect for the child is correct. */
    if (! Tk_IsTopLevel(childPtr)) {
	clipRect clip = childPtr->privatePtr->containerRect;
	if (x * scale != clip.x || y * scale != clip.y) {
	    /*
	     * The child was moved after its container was drawn,
	     * so its clipping rectangle is now in the wrong place.
	     * It is not clear to me why this happens, and I wish
	     * there were an alternative to this crude workaround.
	     */
	    if (TkWaylandGetContainer(childPtr) != NULL) {
		DEBUG_LOG("==============> Bad ClipRects for child %s contained in %s: ",
		       Tk_PathName(childPtr),
		       Tk_PathName(TkWaylandGetContainer(childPtr)));
		DEBUG_LOG("clip xy = %.0f, %0.f: win xy = %.0f, %.0f",
		       clip.x, clip.y, scale * x, scale * y);
#if 0
		TkWindow *container = TkWaylandGetContainer(childPtr);
		TkWaylandQueueExposeEvent(container, 0, 0, Tk_Width(container),
					  Tk_Height(container));
#endif
	    }
	}
    }
    DEBUG_LOG("BeginFrame for %s in toplevel %s of size %dx%d and scale %f",
	Tk_PathName(childPtr), Tk_PathName(winPtr),
	Tk_Width(winPtr), Tk_Height(winPtr), scale);

    /* We must not nest nvgBeginFrame/nvgEndFrame blocks! */
    if (infoPtr->flags & TKWL_IS_DRAWING) {
	Tcl_Panic("Nested call to nvgBeginFrame");
    }
    infoPtr->flags |= TKWL_IS_DRAWING;

    nvgBeginFrame(dcPtr->vg, Tk_Width(winPtr), Tk_Height(winPtr), scale);

    /*
     * Initialize the NVGcontext with data from our gc.  (This must be
     * done *after* calling nvgBeginFrame.)
     */

    TkWaylandApplyGC(dcPtr->vg, gc);

    /*
     * Translate to the widget origin.
     */

    nvgTranslate(dcPtr->vg, x, y);

    return TCL_OK;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandEndDraw --
 *
 *      End a drawing operation.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Pops NanoVG state.
 *      Unbinds pixmap FBO if drawing to pixmap.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandEndDraw(TkWaylandDrawingContext *dcPtr)
{
    if (!dcPtr || !dcPtr->vg) {
	DEBUG_LOG("No drawing context!");
	return;
    }
    /* Drawable is pixmap. */
    if (TkWaylandDrawableIsPixmap(dcPtr->drawable)) {
	TkWaylandPixmap *pixmap = TkWaylandPixmapFromDrawable(dcPtr->drawable);
	TkWlMakeContextCurrent(pixmap->wlWindow);
	nvgluBindFramebuffer(pixmap->fb);
	glViewport(0, 0, pixmap->width, pixmap->height);
	nvgEndFrame(dcPtr->vg);
	nvgluBindFramebuffer(NULL);
	nvgRestore(dcPtr->vg);
	return;
    }
    /* Drawable is window. */
    TkWindow *winPtr = TkWaylandTkWindowFromDrawable(dcPtr->drawable);
    DEBUG_LOG("EndDraw for drawable %lx (%s)", dcPtr->drawable,
	    Tk_PathName(winPtr));
    TkWindow *toplevelPtr = winPtr;
    while (!Tk_IsTopLevel(toplevelPtr)) {
	toplevelPtr = toplevelPtr->parentPtr;
    }
    if (!toplevelPtr->privatePtr || !toplevelPtr->privatePtr->wlWindow) return;
    if (toplevelPtr->flags & TK_ALREADY_DEAD) return;
    TkWlWindow *wlWindow = toplevelPtr->privatePtr->wlWindow;
    if (!isWlWindowValid(wlWindow)) return;
    TkWlInfo *infoPtr = getWlInfo(wlWindow);
    if (!infoPtr) return;
    if (!(infoPtr->flags & TKWL_IS_DRAWING)) return;
    if (IsUnmappedEmptyRoot(toplevelPtr)) {
        nvgCancelFrame(infoPtr->vg);
        infoPtr->flags &= ~TKWL_IS_DRAWING;
        return;
    }

    /*
     * All nvg drawing since the call to nvgBeginFrame happens when we call
     * nvgEndFrame.  The drawing commands have just been queued.  Now they
     * actually get executed.  I think the viewport size should be the same as
     * the framebuffer size and the FBO size (the latter equality being
     * enforced in the FramebufferSizeCallback. But that size may be a
     * multiple of the window size, and the multiplier should be the pixel
     * ratio.
     */

    /* Make our GL context current and set the viewport. */
    TkWlMakeContextCurrent(wlWindow);
    int fbWidth, fbHeight;
    TkWlGetFramebufferSize(wlWindow, &fbWidth, &fbHeight);
    DEBUG_LOG("Framebuffer size is now %d x %d", fbWidth, fbHeight);
    /* Bind our backing store framebuffer. */
    nvgluBindFramebuffer(toplevelPtr->privatePtr->fb);

    DEBUG_LOG("EndDraw: setting viewport to %dx%d", fbWidth, fbHeight);
    glViewport(0, 0, fbWidth, fbHeight);

    /* Check FBO completeness (for now). */
    int status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {

        DEBUG_LOG("FBO is incomplete! (status=0x%x)", status);
    }

    /*
     * Draw the clip mask into the depth buffer.  This must use childPtr
     * (the widget actually being drawn), not winPtr (the enclosing
     * toplevel) -- each TkWindow owns its own clip mask built from its
     * own overlapping children/siblings.  Passing the toplevel here
     * caused every direct child of the toplevel to be masked out of its
     * own draw, since the toplevel's clip mask includes all of its
     * mapped children.
     */

    tkWaylandDrawClipMask(winPtr, wlWindow);

    /*
     * Enable clipping using the depth buffer with depth test GL_LEQUAL.  The
     * call to drawClipMask just set the depth of each fragment inside a
     * clipping rectangle to 0.25.  A fragment provided to the nanoVG fragment
     * shader has depth 0.5. Since 0.5 > 0.25 the nvg fragment shader discards
     * fragments inside of any clip rectangle.  Since 0.5 == 0.5 the nvg
     * pixels are drawn outside of all of the clip rectangles.
     */

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    /* We must not nest nvgBeginFrame/nvgEndFrame blocks! */
    if ((infoPtr->flags & TKWL_IS_DRAWING) == 0) {
	Tcl_Panic("EndFrame without BeginFrame");
    }
    infoPtr->flags &= ~TKWL_IS_DRAWING;
    /* Run all queued nanoVG drawing commands. */
    nvgEndFrame(dcPtr->vg);

    nvgluBindFramebuffer(NULL);
    DEBUG_LOG("Drew %s in toplevel %s",
	    Tk_PathName(winPtr), Tk_PathName(toplevelPtr));


    /*
     * nvgBeginFrame calls nvgSave, but nvgEndFrame does not
     * call nvgRestore.  Maybe it is not important to balance
     * those, but we call nvgRestore here just in case.
     */

    nvgRestore(dcPtr->vg);

    /*
     * Record the damage: the drawing is clipped to the bounds of the
     * window, and to the rectangle of Tk_ClipDrawableToRect if there is
     * one.
     */

    {
	int dx = 0, dy = 0, dw = Tk_Width(winPtr), dh = Tk_Height(winPtr);
	clipRect bounds = winPtr->privatePtr->boundsRect;
	TkWindow *w;

	if (bounds.w > 0 && bounds.h > 0) {
	    dx = (int) bounds.x;
	    dy = (int) bounds.y;
	    dw = (int) bounds.w;
	    dh = (int) bounds.h;
	}
	for (w = winPtr; !Tk_IsTopLevel(w); w = w->parentPtr) {
	    dx += w->changes.x;
	    dy += w->changes.y;
	}
	TkWaylandAddDamage(infoPtr, dx, dy, dw, dh);
    }

    /*
     * Mark the toplevel as needing display unless the dontSwap flag was set
     * by Tk_ClipDrawableToRect.  This triggers a call to TkWlSwapBuffers.
     */

    if (!(infoPtr->flags & TKWL_DONT_SWAP)) {
        infoPtr->flags |= TKWL_NEEDS_DISPLAY;
    } else {
	DEBUG_LOG("dontSwap was set - waiting");
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetNVGContext --
 *
 *	Return the NanoVG context for a drawable.
 *
 * Results:
 *	The NVGcontext pointer, or NULL if shutting down.
 *
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE NVGcontext*
TkWaylandGetNVGContext(
    Drawable drawable)
{
    if (TkWaylandDrawableIsPixmap(drawable)) {
	DEBUG_LOG("Contexts not available for pixmaps yet.");
	return NULL;
    }
    TkWlWindow *wlWindow = TkWaylandGetWlWindowFromDrawable(drawable);
    TkWlInfo *infoPtr = TkWlGetWindowUserPointer(wlWindow);
    if (!infoPtr || shutdownInProgress) {
	DEBUG_LOG("TkWaylandGetNVContext: No UserPointer");
	return NULL;
    }
    return infoPtr->vg;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandFlushConfigures --
 *
 *	Make a roundtrip to the compositor before the client resizes a
 *	window.  The compositor answers a commit of a new window size with a
 *	configure event carrying that size, and the client resizes the window to
 *	the size of each configure event.  If such an answer to an earlier
 *	commit arrived after a new resize, it would undo the resize.  The
 *	roundtrip dispatches these answers before the resize.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Dispatches pending Wayland events.
 *
 *----------------------------------------------------------------------
 */

void
TkWaylandFlushConfigures(void)
{
    if (waylandDisplay != NULL && !shutdownInProgress) {
	wl_display_roundtrip(waylandDisplay);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandWaitForWindowSize --
 *
 *	Wait until the compositor has configured a window to the given size.
 *	TkWlSetWindowSize is asynchronous: the client only reports the new size,
 *	and the FramebufferSizeCallback only runs, when the configure event
 *	answering the commit arrives.  X11 Tk programs, and the Tk tests,
 *	assume that a resize is done when "update" returns.
 *
 *	The wait is bounded, because the compositor may legitimately choose
 *	another size (tiling, minimum size of the decorations).
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Dispatches pending Wayland events, which can call the window callbacks
 *	of any window.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandWaitForWindowSize(
    TkWlWindow *wlWindow,
    int width,
    int height)
{
    int i, w, h;

    if (wlWindow == NULL || waylandDisplay == NULL || shutdownInProgress) {
	return;
    }
    for (i = 0; i < 20; i++) {
	TkWlGetWindowSize(wlWindow, &w, &h);
	if (w == width && h == height) {
	    return;
	}
	wl_display_roundtrip(waylandDisplay);
	TkWlGetWindowSize(wlWindow, &w, &h);
	if (w == width && h == height) {
	    return;
	}
	Tcl_Sleep(5);
    }
    DEBUG_LOG("TkWaylandWaitForWindowSize: gave up waiting for %dx%d, got %dx%d",
	    width, height, w, h);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandWaitForWindowVisible --
 *
 *	Wait until the client reports a window as visible, which happens when the
 *	compositor has configured it for the first time.  The wait is
 *	bounded.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Dispatches pending Wayland events.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandWaitForWindowVisible(
    TkWlWindow *wlWindow)
{
    int i;

    if (wlWindow == NULL || waylandDisplay == NULL || shutdownInProgress) {
	return;
    }
    for (i = 0; i < 20; i++) {
	if (TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_VISIBLE)) {
	    return;
	}
	wl_display_roundtrip(waylandDisplay);
	if (TkWlGetWindowAttrib(wlWindow, TKWL_ATTR_VISIBLE)) {
	    return;
	}
	Tcl_Sleep(5);
    }
    DEBUG_LOG("TkWaylandWaitForWindowVisible: gave up waiting");
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetNVGContextForMeasure --
 *
 *	Return the NanoVG context with the shared GL context current,
 *	suitable for font measurement outside a draw frame.
 *
 * Results:
 *	Returns the NanoVG context or NULL on failure.
 *
 * Side effects:
 *	Makes the GL context for the root window current.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE NVGcontext *
TkWaylandGetNVGContextForMeasure(void)
{
    if (!wlIsInitialized || shutdownInProgress || !mainWlWindow) {
        return NULL;
	}

    TkWlInfo *wlInfoPtr = TkWlGetWindowUserPointer(mainWlWindow);
    if (!wlInfoPtr) {
        return NULL;
    }

    /*
     * Read the NVGcontext straight off TkWlInfo instead of round-tripping
     * through winPtr -> Drawable -> TkWaylandGetNVGContext(), which just
     * re-derives this same field.
     */
    NVGcontext *vg = wlInfoPtr->vg;
    if (!vg) {
        return NULL;
    }

    TkWlMakeContextCurrent(mainWlWindow);

    /*
     * Text metrics (nvgTextBounds / nvgTextGlyphPositions) depend on the
     * devicePxRatio a (font, size) pair was FIRST baked into the shared
     * atlas at -- fontstash does not re-bake at a different resolution
     * later. TkWaylandBeginDraw() always starts its real frame with the
     * target window's actual content scale; without this, a font measured
     * here before it's ever been drawn for real gets baked with no scale
     * set (effectively 1.0) and its advances permanently disagree with
     * what later gets drawn on a HiDPI display. Bracket measurement in a
     * matching-scale frame so whichever path -- measuring or drawing --
     * touches a given (font, size) first bakes it identically.
     *
     * Skip this if a real frame is already active on this window (e.g.
     * measurement invoked reentrantly from inside a draw callback):
     * nvgBeginFrame must never nest (see TKWL_IS_DRAWING elsewhere), and
     * the active frame's scale already applies in that case.
     */
    if (!(wlInfoPtr->flags & TKWL_IS_DRAWING)) {
        float scale;
        int   winW, winH;
        TkWlGetWindowContentScale(mainWlWindow, &scale, NULL);
        TkWlGetWindowSize(mainWlWindow, &winW, &winH);
        nvgResetTransform(vg);
        nvgBeginFrame(vg, winW, winH, scale);
        nvgEndFrame(vg);
        /* nvgEndFrame doesn't pop nvgBeginFrame's internal nvgSave --
         * see the matching nvgRestore() in TkWaylandEndDraw(). */
        nvgRestore(vg);
    }

    return vg;
}

/*
 *----------------------------------------------------------------------
 *
 * Color / GC utilities
 *
 *----------------------------------------------------------------------
 */

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandXColorToNVG --
 *
 *	Convert an XColor structure to an NVGcolor.
 *
 * Results:
 *	Returns an NVGcolor value.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE NVGcolor
TkWaylandXColorToNVG(XColor *xcolor)
{
    if (!xcolor) return nvgRGBA(0, 0, 0, 255);
    return nvgRGBA(xcolor->red >> 8, xcolor->green >> 8, xcolor->blue >> 8, 255);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandPixelToNVG --
 *
 *	Convert a 24-bit RGB pixel value to an NVGcolor.
 *
 * Results:
 *	Returns an NVGcolor value.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE NVGcolor
TkWaylandPixelToNVG(unsigned long pixel)
{
    return nvgRGBA((pixel>>16)&0xFF, (pixel>>8)&0xFF, pixel&0xFF, 255);
}

MODULE_SCOPE TkWlColor
TkWaylandXColorToColor(XColor *xcolor)
{
    if (!xcolor) return TkWlRGBA(0, 0, 0, 255);
    return TkWlRGBA(xcolor->red >> 8, xcolor->green >> 8, xcolor->blue >> 8, 255);
}

MODULE_SCOPE TkWlColor
TkWaylandPixelToColor(unsigned long pixel)
{
    return TkWlRGBA((pixel>>16)&0xFF, (pixel>>8)&0xFF, pixel&0xFF, 255);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandApplyGC --
 *
 *	Apply settings from a graphics context to the NanoVG context.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Modifies the NanoVG context's fill color, stroke color, line
 *	width, line caps, and line joins based on the GC values.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandApplyGC(NVGcontext *vg, GC gc)
{
    if (!vg) return;
    TkWaylandRApplyGC(TkWlNVGRenderer(vg), gc);
}

MODULE_SCOPE void
TkWaylandRApplyGC(TkWlRenderer *r, GC gc)
{
    XGCValues v;
    TkWlColor c;

    if (!r || !gc || shutdownInProgress) return;

    TkWaylandGetGCValues(gc,
        GCForeground|GCLineWidth|GCLineStyle|GCCapStyle|GCJoinStyle, &v);
    c = TkWaylandPixelToColor(v.foreground);
    TkWlRFillColor(r, c);
    TkWlRStrokeColor(r, c);
    TkWlRStrokeWidth(r, v.line_width > 0 ? (float)v.line_width : 1.0f);
    switch (v.cap_style) {
        case CapRound:      TkWlRLineCap(r, TKWL_ROUND);  break;
        case CapProjecting: TkWlRLineCap(r, TKWL_SQUARE); break;
        default:            TkWlRLineCap(r, TKWL_BUTT);   break;
    }
    switch (v.join_style) {
        case JoinRound: TkWlRLineJoin(r, TKWL_ROUND); break;
        case JoinBevel: TkWlRLineJoin(r, TKWL_BEVEL); break;
        default:        TkWlRLineJoin(r, TKWL_MITER); break;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * Tk platform entry points
 *
 *----------------------------------------------------------------------
 */

/*
 *----------------------------------------------------------------------
 *
 * TkpInit --
 *
 *	Initialize the Tk platform-specific layer for Wayland.
 *	Called during interpreter initialization.
 *
 * Results:
 *	TCL_OK on success, TCL_ERROR on failure.
 *
 * Side effects:
 *	Connects to the compositor, NanoVG, NanoVG, and various
 *	Tk extensions (tray, system notifications, printing, accessibility).
 *
 *----------------------------------------------------------------------
 */

int
TkpInit(Tcl_Interp *interp)
{
    if (TkWaylandInitialize(interp) != TCL_OK) return TCL_ERROR;
    Tk_WaylandSetupTkNotifier();
    Tktray_Init(interp);
    SysNotify_Init(interp);
    Cups_Init(interp);
    Icu_Init(interp);
    TkWaylandAccessibility_Init(interp);
    TkWaylandKeyInit();
    TkWaylandMenuInit();

    return TCL_OK;
}

/*
 *----------------------------------------------------------------------
 *
 * TkpGetAppName --
 *
 *	Extract the application name from argv0 for use in window titles.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Appends the application name to the Tcl_DString.
 *
 *----------------------------------------------------------------------
 */

void
TkpGetAppName(Tcl_Interp *interp, Tcl_DString *namePtr)
{
    const char *p, *name = Tcl_GetVar2(interp, "argv0", NULL, TCL_GLOBAL_ONLY);
    if (!name || !*name) name = "tk";
    else { p = strrchr(name, '/'); if (p) name = p+1; }
    Tcl_DStringAppend(namePtr, name, TCL_INDEX_NONE);
}

/*
 *----------------------------------------------------------------------
 *
 * Wayland app_id support
 *
 *	The wl app_id is the portable, compositor-native way toplevel
 *	icons (and taskbar/dock grouping) work on Wayland: the compositor
 *	matches app_id against an installed .desktop file's basename
 *	(and secondarily StartupWMClass) and draws that icon itself.
 *
 *	We force the root window's app_id to "tk" (the installed
 *	tk.desktop basename) so the custom Icon= is used even when
 *	argv0 is a versioned binary such as "wish9.1".  Later toplevels
 *	still pick up the current [tk appname] value via
 *	TkWaylandSyncAppId so an explicit rename continues to work for
 *	windows created after the rename.
 *
 *----------------------------------------------------------------------
 */

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandSetAppId --
 *
 *	Records the desired Wayland app_id and arranges for it to be
 *	applied to toplevels created from this point on.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Windows created from this point on get the new app_id.  Windows
 *	created before keep the app_id that they were created with.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandSetAppId(const char *appId)
{
    if (appId == NULL || *appId == '\0') {
        return;
    }
    if (waylandAppId && strcmp(waylandAppId, appId) == 0) {
        return;
    }
    if (waylandAppId) {
        ckfree(waylandAppId);
    }
    waylandAppId = (char *)ckalloc(strlen(appId) + 1);
    strcpy(waylandAppId, appId);

    if (mainWlWindow != NULL) {
        DEBUG_LOG("TkWaylandSetAppId: root window already exists; "
                "app_id '%s' will apply to new toplevels only",
                waylandAppId);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetAppId --
 *
 *	Returns the current Wayland app_id, or NULL if none has been set.
 *
 * Results:
 *	The app_id string, or NULL.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE const char *
TkWaylandGetAppId(void)
{
    return waylandAppId;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandSyncAppId --
 *
 *	Pulls the current Tk application name by invoking the existing
 *	generic [tk appname] query form and reading its result, then
 *	applies it as the Wayland app_id via TkWaylandSetAppId.  A
 *	no-op if there's no main window yet or the query fails.
 *	Saves/restores the interpreter's result and error state.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	See TkWaylandSetAppId.
 *
 *----------------------------------------------------------------------
 */

static void
TkWaylandSyncAppId(Tcl_Interp *interp)
{
    Tcl_InterpState state;
    const char *name;

    if (interp == NULL) {
        return;
    }

    /*
     * Save the state before calling Tk_MainWindow(): it sets an error
     * result when the application is not (or no longer) registered.
     */
    state = Tcl_SaveInterpState(interp, TCL_OK);
    if (Tk_MainWindow(interp) != NULL
	    && Tcl_EvalEx(interp, "tk appname", -1, TCL_EVAL_GLOBAL) == TCL_OK) {
        name = Tcl_GetStringResult(interp);
        if (name != NULL && *name != '\0') {
	    Tcl_DString defaultName;
	    Tcl_Size length;

	    /*
	     * Keep the app_id "tk" (see TkWaylandInitialize) while the
	     * application has its default name, possibly with a suffix such
	     * as " #2"; use the name only if it was set with "-name" or
	     * "tk appname".
	     */
	    Tcl_DStringInit(&defaultName);
	    TkpGetAppName(interp, &defaultName);
	    length = Tcl_DStringLength(&defaultName);
	    if (strncmp(name, Tcl_DStringValue(&defaultName), length) == 0
		    && (name[length] == '\0'
		    || strncmp(name + length, " #", 2) == 0)) {
		name = "tk";
	    }
            TkWaylandSetAppId(name);
	    Tcl_DStringFree(&defaultName);
        }
    }
    Tcl_RestoreInterpState(interp, state);
}

/*
 *----------------------------------------------------------------------
 *
 * TkpDisplayWarning --
 *
 *	Display a warning message to stderr.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Writes the warning message to the standard error channel.
 *
 *----------------------------------------------------------------------
 */

void
TkpDisplayWarning(const char *msg, const char *title)
{
    Tcl_Channel ch = Tcl_GetStdChannel(TCL_STDERR);
    if (ch) {
        Tcl_WriteChars(ch, title, TCL_INDEX_NONE);
        Tcl_WriteChars(ch, ": ", 2);
        Tcl_WriteChars(ch, msg,  TCL_INDEX_NONE);
        Tcl_WriteChars(ch, "\n", 1);
    }
}


/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetWlWindow --
 *
 *	Retrieves the Wayland window associated with a Tk window.
 *
 * Results:
 *	Window pointer returned.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWlWindow*
TkWaylandGetWlWindow(
    TkWindow *winPtr)
{
    TkWindow *toplevelPtr = winPtr;
    while (!Tk_IsTopLevel(toplevelPtr)) {
	toplevelPtr = toplevelPtr->parentPtr;
    }
    if (toplevelPtr->privatePtr) {
	return toplevelPtr->privatePtr->wlWindow;
    }
    return NULL;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetWlWindowFromDrawable --
 *
 *	Retrieves the Wayland window associated with a Drawable.
 *
 * Results:
 *	Window pointer returned.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWlWindow *
TkWaylandGetWlWindowFromDrawable(Drawable drawable)
{
    TkWindow *winPtr = TkWaylandTkWindowFromDrawable(drawable);
    return TkWaylandGetWlWindow(winPtr);
}


/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetTkWindow --
 *
 *	Retrieves the Tk window associated with a Wayland window.
 *
 * Results:
 *	Window pointer returned.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWindow*
TkWaylandGetTkWindow(TkWlWindow *wlWindow)
{
    TkWlInfo *infoPtr = TkWlGetWindowUserPointer(wlWindow);
    if (!infoPtr) {
	DEBUG_LOG("TkWaylandGetTkWindow: No UserPointer.");
	return NULL;
    }
    if (!infoPtr->winPtr) {
	DEBUG_LOG("TkWaylandGetTkWindow: No winPtr in User data.");
	return NULL;
    }

    return infoPtr->winPtr;
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
