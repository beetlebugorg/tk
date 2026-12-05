/*
 * tkWaylandSurface.c --
 *
 *	The toplevel windows of the Wayland client of Tk.  A TkWlWindow is a
 *	wl_surface with an output of the device (tkWaylandRender.h): with
 *	the GL device, a wl_egl_window, an EGL surface and an EGL context of
 *	its own.  While the window is shown, the surface has the role of an
 *	xdg_toplevel.
 *
 *	A hidden window has no role.  Tk draws into it and swaps its buffers
 *	before the first show, so TkWlShowWindow detaches the buffer before
 *	it creates the xdg_surface, as xdg-shell requires.  The show waits
 *	for the first configure event, and the window is visible from that
 *	event on.
 *
 *	The compositor draws the decorations when it offers
 *	zxdg_decoration_manager_v1.  Otherwise libdecor draws them, and the
 *	libdecor frame owns the xdg objects of the window.  Without a
 *	plugin of libdecor, a window has no decorations.
 *
 *	The size of a window is in surface coordinates.  The size of the
 *	framebuffer is that size times the scale of the window.  With
 *	wp_fractional_scale_v1 and wp_viewporter, the scale is the preferred
 *	scale of the compositor, and a viewport maps the buffer to the size
 *	of the window.  Without them, it is the largest integer scale of the
 *	outputs that the surface is on, as the buffer scale of the surface.
 *	For tests, TK_WAYLAND_DEBUG_SCALE120 (for example 180 for 1.5) gives
 *	a fixed fractional scale through a viewport alone, with a compositor
 *	that has no wp_fractional_scale_v1.
 *
 * Copyright © 2026 Kevin Walzer
 * Copyright © 2026 Marc Culler
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkInt.h"
#include "tkWaylandInt.h"
#include "tkWaylandDisplay.h"
#include "xdg-shell-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include <libdecor.h>
#include <math.h>
#include <string.h>

static TkWlWindow *windowList = NULL;
static TkWlWindow *currentWindow = NULL;

#define CALLBACK(win, name) \
    ((win)->callbacks && (win)->callbacks->name ? (win)->callbacks->name : NULL)

static void	CreateShellObjects(TkWlWindow *win);
static void	DestroyShellObjects(TkWlWindow *win);
static void	ApplyParent(TkWlWindow *win);
static void	ResizeWindow(TkWlWindow *win, int width, int height);
static void	ResizeFramebuffer(TkWlWindow *win);
static void	SetOpaqueRegion(TkWlWindow *win);
static void	UpdateSizeLimits(TkWlWindow *win);
static void	UpdateScale(TkWlWindow *win);
static int	WindowScale120(TkWlWindow *win);
static void	ScaleChildren(TkWlWindow *win);

/*
 *----------------------------------------------------------------------
 *
 * Surface listener --
 *
 *	Tracks the outputs that a surface is on, for its scale.
 *
 *----------------------------------------------------------------------
 */

static void
SurfaceEnter(
    void *data,
    TCL_UNUSED(struct wl_surface *),
    struct wl_output *output)
{
    TkWlWindow *win = (TkWlWindow *) data;

    if (win->numOutputs < TKWL_MAX_SURFACE_OUTPUTS) {
	win->outputs[win->numOutputs++] = output;
    }
    UpdateScale(win);
}

static void
SurfaceLeave(
    void *data,
    TCL_UNUSED(struct wl_surface *),
    struct wl_output *output)
{
    TkWlWindow *win = (TkWlWindow *) data;
    int i;

    for (i = 0; i < win->numOutputs; i++) {
	if (win->outputs[i] == output) {
	    win->outputs[i] = win->outputs[--win->numOutputs];
	    break;
	}
    }
    UpdateScale(win);
}

static const struct wl_surface_listener surfaceListener = {
    SurfaceEnter,
    SurfaceLeave
};

/*
 *----------------------------------------------------------------------
 *
 * UpdateScale --
 *
 *	Sets the buffer scale of a window to the largest scale of the
 *	outputs that it is on, and resizes its framebuffer when the scale
 *	changes.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets the buffer scale of the surface and resizes the framebuffer.
 *
 *----------------------------------------------------------------------
 */

static void
UpdateScale(
    TkWlWindow *win)
{
    int i, scale = 1;

    if (win->viewport && (win->fractionalScale || win->scale120 > 0)) {
	return;
    }
    for (i = 0; i < win->numOutputs; i++) {
	int s = TkWlOutputScale(TkWlOutputFromProxy(win->outputs[i]));

	if (s > scale) {
	    scale = s;
	}
    }
    if (scale == win->bufferScale) {
	return;
    }
    /*
     * The surface gets the new buffer scale with the next buffer
     * (TkWlSwapBuffers).  A commit of the old buffer with the new scale
     * is a protocol error when the size of the buffer is not a multiple
     * of the scale.
     */

    win->bufferScale = scale;
    ResizeFramebuffer(win);
    if (win->visible && CALLBACK(win, refresh)) {
	win->callbacks->refresh(win);
    }
    ScaleChildren(win);
}

/*
 *----------------------------------------------------------------------
 *
 * PreferredScale --
 *
 *	The listener of wp_fractional_scale_v1: the compositor tells the
 *	scale that it wants for the buffer of a window, in 1/120.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Changes the scale of the window and resizes its framebuffer.
 *
 *----------------------------------------------------------------------
 */

static void
PreferredScale(
    void *data,
    TCL_UNUSED(struct wp_fractional_scale_v1 *),
    uint32_t scale120)
{
    TkWlWindow *win = (TkWlWindow *) data;

    if ((int) scale120 == win->scale120 || scale120 == 0) {
	return;
    }
    win->scale120 = (int) scale120;
    ResizeFramebuffer(win);
    if (win->visible && CALLBACK(win, refresh)) {
	win->callbacks->refresh(win);
    }
    ScaleChildren(win);
}

/*
 *----------------------------------------------------------------------
 *
 * WindowScale120, ScaleChildren, TkWlSetWindowScaleParent --
 *
 *	The hidden window of an override-redirect toplevel or a menu is
 *	never shown, so the compositor sends no scale for it.  It takes
 *	the scale of the window of its popup, from the first draw on, and
 *	follows each change of that scale.
 *
 * Results:
 *	WindowScale120 returns the scale of a window times 120.
 *
 * Side effects:
 *	ScaleChildren and TkWlSetWindowScaleParent resize the framebuffer
 *	of the hidden windows.
 *
 *----------------------------------------------------------------------
 */

static int
WindowScale120(
    TkWlWindow *win)
{
    int depth;

    for (depth = 0; win->scaleParent && depth < 8; depth++) {
	win = win->scaleParent;
    }
    if (win->viewport && win->scale120 > 0) {
	return win->scale120;
    }
    return win->bufferScale * 120;
}

static void
ScaleChildren(
    TkWlWindow *win)
{
    TkWlWindow *child;

    for (child = windowList; child; child = child->nextPtr) {
	if (child->scaleParent == win) {
	    ResizeFramebuffer(child);
	}
    }
}

void
TkWlSetWindowScaleParent(
    TkWlWindow *win,
    TkWlWindow *parent)
{
    if (win == NULL || parent == win || win->scaleParent == parent) {
	return;
    }
    win->scaleParent = parent;
    ResizeFramebuffer(win);
}

static const struct wp_fractional_scale_v1_listener fractionalScaleListener = {
    PreferredScale
};

/*
 *----------------------------------------------------------------------
 *
 * TkWlTestSetWindowScale --
 *
 *	For the tests: acts as if the compositor sent the preferred scale
 *	scale120.  Gives the window a viewport if it has none.  Returns 0
 *	when the compositor has no viewporter.
 *
 *----------------------------------------------------------------------
 */

int
TkWlTestSetWindowScale(
    TkWlWindow *win,
    int scale120)
{
    if (scale120 <= 0 || (win->viewport == NULL && tkWl.viewporter == NULL)) {
	return 0;
    }
    if (win->viewport == NULL) {
	win->viewport = wp_viewporter_get_viewport(tkWl.viewporter,
		win->surface);
    }
    if (win->fractionalScale) {
	/* The scale of the compositor must not replace the test scale. */
	wp_fractional_scale_v1_destroy(win->fractionalScale);
	win->fractionalScale = NULL;
    }
    PreferredScale(win, NULL, (uint32_t) scale120);
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlOutputScaleChanged --
 *
 *	Called when the scale of an output changes, or when an output goes
 *	away.  Updates the scale of each window.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Forgets the outputs that went away and updates the scale of each
 *	window.
 *
 *----------------------------------------------------------------------
 */

void
TkWlOutputScaleChanged(void)
{
    TkWlWindow *win;

    for (win = windowList; win; win = win->nextPtr) {
	int i;

	for (i = 0; i < win->numOutputs; i++) {
	    if (TkWlOutputFromProxy(win->outputs[i]) == NULL) {
		win->outputs[i--] = win->outputs[--win->numOutputs];
	    }
	}
	UpdateScale(win);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * ResizeFramebuffer, ResizeWindow, SetOpaqueRegion --
 *
 *	Apply a new size or scale to the framebuffer and to the opaque
 *	region of a window, and tell Tk the size of the framebuffer.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Changes the size of the framebuffer, the destination of the
 *	viewport, and the opaque region of the surface, and calls the
 *	callback of the framebuffer size.
 *
 *----------------------------------------------------------------------
 */

static void
ResizeFramebuffer(
    TkWlWindow *win)
{
    if (win->scaleParent) {
	int scale120 = WindowScale120(win);

	win->fbWidth = (win->width * scale120 + 60) / 120;
	win->fbHeight = (win->height * scale120 + 60) / 120;
    } else if (win->viewport && win->scale120 > 0) {
	win->fbWidth = (win->width * win->scale120 + 60) / 120;
	win->fbHeight = (win->height * win->scale120 + 60) / 120;
	wp_viewport_set_destination(win->viewport, win->width, win->height);
    } else {
	win->fbWidth = win->width * win->bufferScale;
	win->fbHeight = win->height * win->bufferScale;
    }
    if (win->output) {
	tkWlDevice->resizeWindow(win, win->fbWidth, win->fbHeight);
    }
    SetOpaqueRegion(win);
    if (CALLBACK(win, framebufferSize)) {
	win->callbacks->framebufferSize(win, win->fbWidth, win->fbHeight);
    }
}

static void
ResizeWindow(
    TkWlWindow *win,
    int width,
    int height)
{
    if (width < 1) {
	width = 1;
    }
    if (height < 1) {
	height = 1;
    }
    if (width == win->width && height == win->height) {
	return;
    }
    win->width = width;
    win->height = height;
    ResizeFramebuffer(win);
}

static void
SetOpaqueRegion(
    TkWlWindow *win)
{
    struct wl_region *region = wl_compositor_create_region(tkWl.compositor);

    wl_region_add(region, 0, 0, win->width, win->height);
    wl_surface_set_opaque_region(win->surface, region);
    wl_region_destroy(region);
}

/*
 *----------------------------------------------------------------------
 *
 * UpdateSizeLimits --
 *
 *	Sends the size limits of a window to the compositor.  A window that
 *	is not resizable has its current size as both limits.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sends the minimum and the maximum size to the xdg_toplevel.
 *
 *----------------------------------------------------------------------
 */

static void
UpdateSizeLimits(
    TkWlWindow *win)
{
    int minW, minH, maxW, maxH;

    if (win->resizable) {
	minW = win->minWidth == TKWL_DONT_CARE ? 0 : win->minWidth;
	minH = win->minHeight == TKWL_DONT_CARE ? 0 : win->minHeight;
	maxW = win->maxWidth == TKWL_DONT_CARE ? 0 : win->maxWidth;
	maxH = win->maxHeight == TKWL_DONT_CARE ? 0 : win->maxHeight;
    } else {
	minW = maxW = win->width;
	minH = maxH = win->height;
    }
    if (win->frame) {
	libdecor_frame_set_min_content_size(win->frame, minW, minH);
	libdecor_frame_set_max_content_size(win->frame, maxW, maxH);
	if (win->resizable) {
	    libdecor_frame_set_capabilities(win->frame, LIBDECOR_ACTION_RESIZE);
	} else {
	    libdecor_frame_unset_capabilities(win->frame,
		    LIBDECOR_ACTION_RESIZE);
	}
    } else if (win->xdgToplevel) {
	xdg_toplevel_set_min_size(win->xdgToplevel, minW, minH);
	xdg_toplevel_set_max_size(win->xdgToplevel, maxW, maxH);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * ApplyConfigure --
 *
 *	Applies the state and the size of a configure event.  A size of 0
 *	lets Tk keep its size.  Outside the maximized and the fullscreen
 *	states, the size keeps the aspect ratio of the window.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Changes the state and the size of the window, marks it visible, and
 *	calls its callbacks for the maximized state and for a redraw.
 *
 *----------------------------------------------------------------------
 */

static void
ApplyConfigure(
    TkWlWindow *win,
    int width,
    int height,
    int maximized,
    int fullscreen)
{
    if (maximized != win->maximized) {
	win->maximized = maximized;
	if (CALLBACK(win, maximize)) {
	    win->callbacks->maximize(win, maximized);
	}
    }
    win->fullscreen = fullscreen;
    if (width > 0 && height > 0) {
	if (!maximized && !fullscreen
		&& win->aspectNumer != TKWL_DONT_CARE
		&& win->aspectDenom != TKWL_DONT_CARE) {
	    double aspect = (double) win->aspectNumer / win->aspectDenom;

	    if ((double) width / height < aspect) {
		height = (int) (width / aspect);
	    } else {
		width = (int) (height * aspect);
	    }
	}
	if (width != win->width || height != win->height) {
	    ResizeWindow(win, width, height);
	    if (win->visible && CALLBACK(win, refresh)) {
		win->callbacks->refresh(win);
	    }
	}
    }
    if (!win->visible) {
	win->visible = 1;
	if (CALLBACK(win, refresh)) {
	    win->callbacks->refresh(win);
	}
    }
}

/*
 *----------------------------------------------------------------------
 *
 * xdg_toplevel and xdg_surface listeners --
 *
 *	The toplevel configure gives the size and the states.  The surface
 *	configure ends the sequence: Tk acknowledges it and applies it.
 *
 *----------------------------------------------------------------------
 */

static void
ToplevelConfigure(
    void *data,
    TCL_UNUSED(struct xdg_toplevel *),
    int32_t width,
    int32_t height,
    struct wl_array *states)
{
    TkWlWindow *win = (TkWlWindow *) data;
    uint32_t *state;

    win->pendingWidth = width;
    win->pendingHeight = height;
    win->pendingMaximized = 0;
    win->pendingFullscreen = 0;
    wl_array_for_each(state, states) {
	switch (*state) {
	case XDG_TOPLEVEL_STATE_MAXIMIZED:
	    win->pendingMaximized = 1;
	    break;
	case XDG_TOPLEVEL_STATE_FULLSCREEN:
	    win->pendingFullscreen = 1;
	    break;
	default:
	    break;
	}
    }
}

static void
ToplevelClose(
    void *data,
    TCL_UNUSED(struct xdg_toplevel *))
{
    TkWlWindow *win = (TkWlWindow *) data;

    win->shouldClose = 1;
    if (CALLBACK(win, close)) {
	win->callbacks->close(win);
    }
}

/*
 * xdg_wm_base is bound at version 1, so the toplevel gets no
 * configure_bounds (version 4) and no wm_capabilities (version 5).
 */

static const struct xdg_toplevel_listener toplevelListener = {
    .configure = ToplevelConfigure,
    .close = ToplevelClose
};

static void
XdgSurfaceConfigure(
    void *data,
    struct xdg_surface *xdgSurface,
    uint32_t serial)
{
    TkWlWindow *win = (TkWlWindow *) data;

    if (!win->presented) {
	TkWlTimeMark("configure");
    }
    xdg_surface_ack_configure(xdgSurface, serial);
    ApplyConfigure(win, win->pendingWidth, win->pendingHeight,
	    win->pendingMaximized, win->pendingFullscreen);
}

static const struct xdg_surface_listener xdgSurfaceListener = {
    XdgSurfaceConfigure
};

/*
 *----------------------------------------------------------------------
 *
 * CreateShellObjects, DestroyShellObjects --
 *
 *	Give the surface of a window the role of an xdg_toplevel with the
 *	title, the application id, the size limits and the state of the
 *	window; take the role away again.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Makes or destroys the xdg_surface, the xdg_toplevel, and the
 *	decoration object of the window.
 *
 *----------------------------------------------------------------------
 */

static void
DecorationConfigure(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct zxdg_toplevel_decoration_v1 *),
    TCL_UNUSED(uint32_t))	/* mode */
{
}

static const struct zxdg_toplevel_decoration_v1_listener decorationListener = {
    DecorationConfigure
};

static void
SetDecorationMode(
    TkWlWindow *win)
{
    if (win->decoration) {
	zxdg_toplevel_decoration_v1_set_mode(win->decoration, win->decorated
		? ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
		: ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
    } else if (win->frame) {
	libdecor_frame_set_visibility(win->frame, win->decorated);
    }
}

/*
 * The frame interface of libdecor: the same steps as the listeners of the
 * xdg objects above.  The frame needs a commit of its state after each
 * configure, and after each change of the size by Tk.
 */

static void
FrameConfigure(
    struct libdecor_frame *frame,
    struct libdecor_configuration *configuration,
    void *data)
{
    TkWlWindow *win = (TkWlWindow *) data;
    enum libdecor_window_state windowState;
    struct libdecor_state *state;
    int width = 0, height = 0, maximized = 0, fullscreen = 0;

    if (!libdecor_configuration_get_content_size(configuration, frame,
	    &width, &height)) {
	width = height = 0;
    }
    if (libdecor_configuration_get_window_state(configuration,
	    &windowState)) {
	maximized = (windowState & LIBDECOR_WINDOW_STATE_MAXIMIZED) != 0;
	fullscreen = (windowState & LIBDECOR_WINDOW_STATE_FULLSCREEN) != 0;
    }
    ApplyConfigure(win, width, height, maximized, fullscreen);
    state = libdecor_state_new(win->width, win->height);
    libdecor_frame_commit(frame, state, configuration);
    libdecor_state_free(state);
}

static void
FrameClose(
    TCL_UNUSED(struct libdecor_frame *),
    void *data)
{
    ToplevelClose(data, NULL);
}

static void
FrameCommit(
    TCL_UNUSED(struct libdecor_frame *),
    void *data)
{
    TkWlWindow *win = (TkWlWindow *) data;

    wl_surface_commit(win->surface);
}

static void
FrameDismissPopup(
    TCL_UNUSED(struct libdecor_frame *),
    TCL_UNUSED(const char *),	/* seat name */
    TCL_UNUSED(void *))
{
}

static struct libdecor_frame_interface frameInterface = {
    FrameConfigure,
    FrameClose,
    FrameCommit,
    FrameDismissPopup,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};

static void
CreateShellObjects(
    TkWlWindow *win)
{
    if (tkWl.libdecor && !tkWl.decorationManager) {
	win->frame = libdecor_decorate(tkWl.libdecor, win->surface,
		&frameInterface, win);
	if (win->frame) {
	    if (win->title) {
		libdecor_frame_set_title(win->frame, win->title);
	    }
	    if (win->appId) {
		libdecor_frame_set_app_id(win->frame, win->appId);
	    }
	    UpdateSizeLimits(win);
	    if (win->parent) {
		ApplyParent(win);
	    }
	    SetDecorationMode(win);
	    if (win->monitor) {
		libdecor_frame_set_fullscreen(win->frame,
			TkWlOutputProxy(win->monitor));
	    } else if (win->maximized) {
		libdecor_frame_set_maximized(win->frame);
	    }
	    libdecor_frame_map(win->frame);
	    return;
	}
    }
    win->xdgSurface = xdg_wm_base_get_xdg_surface(tkWl.wmBase, win->surface);
    xdg_surface_add_listener(win->xdgSurface, &xdgSurfaceListener, win);
    win->xdgToplevel = xdg_surface_get_toplevel(win->xdgSurface);
    xdg_toplevel_add_listener(win->xdgToplevel, &toplevelListener, win);
    if (win->title) {
	xdg_toplevel_set_title(win->xdgToplevel, win->title);
    }
    if (win->appId) {
	xdg_toplevel_set_app_id(win->xdgToplevel, win->appId);
    }
    if (win->parent) {
	ApplyParent(win);
    }
    if (win->monitor) {
	xdg_toplevel_set_fullscreen(win->xdgToplevel,
		TkWlOutputProxy(win->monitor));
    } else if (win->maximized) {
	xdg_toplevel_set_maximized(win->xdgToplevel);
    }
    UpdateSizeLimits(win);
    if (tkWl.decorationManager) {
	win->decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(
		tkWl.decorationManager, win->xdgToplevel);
	zxdg_toplevel_decoration_v1_add_listener(win->decoration,
		&decorationListener, win);
	SetDecorationMode(win);
    }
}

static void
DestroyShellObjects(
    TkWlWindow *win)
{
    if (win->frame) {
	libdecor_frame_unref(win->frame);
	win->frame = NULL;
    }
    if (win->decoration) {
	zxdg_toplevel_decoration_v1_destroy(win->decoration);
	win->decoration = NULL;
    }
    if (win->xdgToplevel) {
	xdg_toplevel_destroy(win->xdgToplevel);
	win->xdgToplevel = NULL;
    }
    if (win->xdgSurface) {
	xdg_surface_destroy(win->xdgSurface);
	win->xdgSurface = NULL;
    }
}

static int
HasRole(
    TkWlWindow *win)
{
    return win->xdgToplevel != NULL || win->frame != NULL;
}

static void
DestroyScaleObjects(
    TkWlWindow *win)
{
    if (win->fractionalScale) {
	wp_fractional_scale_v1_destroy(win->fractionalScale);
	win->fractionalScale = NULL;
    }
    if (win->viewport) {
	wp_viewport_destroy(win->viewport);
	win->viewport = NULL;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlCreateWindow --
 *
 *	Creates a hidden window with a GL context.  The context shares its
 *	objects with the context of share, if share is not NULL.
 *
 * Results:
 *	The window, or NULL on failure.
 *
 * Side effects:
 *	Makes the surface of the window and adds the window to the list of
 *	windows.
 *
 *----------------------------------------------------------------------
 */

TkWlWindow *
TkWlCreateWindow(
    int width,
    int height,
    const char *title,
    const char *appId,
    TkWlWindow *share)
{
    TkWlWindow *win;

    if (tkWl.display == NULL || !TkWlDeviceInit()) {
	return NULL;
    }
    win = (TkWlWindow *) Tcl_Alloc(sizeof(TkWlWindow));
    memset(win, 0, sizeof(TkWlWindow));
    win->width = width > 0 ? width : 1;
    win->height = height > 0 ? height : 1;
    win->bufferScale = 1;
    win->bufferScaleSent = 1;
    win->fbWidth = win->width;
    win->fbHeight = win->height;
    win->minWidth = win->minHeight = TKWL_DONT_CARE;
    win->maxWidth = win->maxHeight = TKWL_DONT_CARE;
    win->aspectNumer = win->aspectDenom = TKWL_DONT_CARE;
    win->resizable = 1;
    win->decorated = 1;
    if (title) {
	win->title = (char *) Tcl_Alloc(strlen(title) + 1);
	strcpy(win->title, title);
    }
    if (appId) {
	win->appId = (char *) Tcl_Alloc(strlen(appId) + 1);
	strcpy(win->appId, appId);
    }

    win->surface = wl_compositor_create_surface(tkWl.compositor);
    wl_surface_add_listener(win->surface, &surfaceListener, win);
    SetOpaqueRegion(win);
    if (tkWl.fractionalScaleManager && tkWl.viewporter) {
	win->viewport = wp_viewporter_get_viewport(tkWl.viewporter,
		win->surface);
	win->fractionalScale = wp_fractional_scale_manager_v1_get_fractional_scale(
		tkWl.fractionalScaleManager, win->surface);
	wp_fractional_scale_v1_add_listener(win->fractionalScale,
		&fractionalScaleListener, win);
    }
    if (tkWl.viewporter && getenv("TK_WAYLAND_DEBUG_SCALE120")) {
	int scale120 = atoi(getenv("TK_WAYLAND_DEBUG_SCALE120"));

	if (scale120 > 480) {
	    scale120 = 480;		/* Scale 4, as testwaylandscale. */
	}
	if (scale120 >= 120) {
	    if (win->viewport == NULL) {
		win->viewport = wp_viewporter_get_viewport(tkWl.viewporter,
			win->surface);
	    }
	    if (win->fractionalScale) {
		wp_fractional_scale_v1_destroy(win->fractionalScale);
		win->fractionalScale = NULL;
	    }
	    win->scale120 = scale120;
	}
    }

    if (!tkWlDevice->attachWindow(win, share)) {
	DestroyScaleObjects(win);
	wl_surface_destroy(win->surface);
	Tcl_Free(win->title);
	Tcl_Free(win->appId);
	Tcl_Free(win);
	return NULL;
    }
    win->nextPtr = windowList;
    windowList = win;
    return win;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlDestroyWindow --
 *
 *	Destroys a window, its role, its output and its surface.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Removes the window from the list of windows and frees it.
 *
 *----------------------------------------------------------------------
 */

void
TkWlDestroyWindow(
    TkWlWindow *win)
{
    TkWlWindow **linkPtr;

    if (win == NULL) {
	return;
    }
    for (linkPtr = &windowList; *linkPtr; linkPtr = &(*linkPtr)->nextPtr) {
	if (*linkPtr == win) {
	    *linkPtr = win->nextPtr;
	    break;
	}
    }
    {
	TkWlWindow *child;

	for (child = windowList; child; child = child->nextPtr) {
	    if (child->parent == win) {
		TkWlSetWindowParent(child, NULL);
	    }
	    if (child->scaleParent == win) {
		TkWlSetWindowScaleParent(child, NULL);
	    }
	}
    }
    win->callbacks = NULL;
    if (win->frameCallback) {
	wl_callback_destroy(win->frameCallback);
	win->frameCallback = NULL;
    }
    TkWlSeatForgetWindow(win);
    if (currentWindow == win) {
	tkWlDevice->makeCurrent(NULL);
	currentWindow = NULL;
    }
    if (win->activationToken) {
	xdg_activation_token_v1_destroy(win->activationToken);
    }
    DestroyShellObjects(win);
    tkWlDevice->detachWindow(win);
    DestroyScaleObjects(win);
    wl_surface_destroy(win->surface);
    Tcl_Free(win->title);
    Tcl_Free(win->appId);
    Tcl_Free(win);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlShowWindow, TkWlHideWindow --
 *
 *	Give a window its role and wait for the first configure event; take
 *	the role and the buffer away.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	TkWlShowWindow makes the role of the window and dispatches events
 *	until the first configure.  TkWlHideWindow destroys the role and
 *	detaches the buffer.
 *
 *----------------------------------------------------------------------
 */

void
TkWlShowWindow(
    TkWlWindow *win)
{
    if (HasRole(win)) {
	return;
    }
    if (win->hasBuffer) {
	wl_surface_attach(win->surface, NULL, 0, 0);
	wl_surface_commit(win->surface);
	win->hasBuffer = 0;
    }

    /*
     * A present before the role (Tk draws before it maps a window) asks
     * for a frame callback.  The compositor does not show a surface with
     * no role, so the callback can come late or never.  The first present
     * after the map must not wait for it.
     */

    if (win->frameCallback) {
	wl_callback_destroy(win->frameCallback);
	win->frameCallback = NULL;
    }
    TkWlTimeMark("map");
    CreateShellObjects(win);
    if (!win->frame) {
	wl_surface_commit(win->surface);
    }
    wl_display_roundtrip(tkWl.display);
}

void
TkWlHideWindow(
    TkWlWindow *win)
{
    if (!HasRole(win)) {
	return;
    }
    DestroyShellObjects(win);
    wl_surface_attach(win->surface, NULL, 0, 0);
    wl_surface_commit(win->surface);
    win->visible = 0;
    win->hasBuffer = 0;
    win->presented = 0;

    /*
     * The compositor need not call back for a frame of a surface that it
     * no longer shows.  The next present must not wait for it.
     */

    if (win->frameCallback) {
	wl_callback_destroy(win->frameCallback);
	win->frameCallback = NULL;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlFocusWindow --
 *
 *	Asks the compositor to activate a window, with a token of
 *	xdg_activation_v1.  The compositor may refuse.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Asks for a token of xdg_activation_v1.  When the token comes, asks
 *	the compositor to activate the window.
 *
 *----------------------------------------------------------------------
 */

static void
ActivationTokenDone(
    void *data,
    struct xdg_activation_token_v1 *token,
    const char *tokenString)
{
    TkWlWindow *win = (TkWlWindow *) data;

    xdg_activation_v1_activate(tkWl.activation, tokenString, win->surface);
    xdg_activation_token_v1_destroy(token);
    win->activationToken = NULL;
}

static const struct xdg_activation_token_v1_listener activationTokenListener = {
    ActivationTokenDone
};

void
TkWlFocusWindow(
    TkWlWindow *win)
{
    uint32_t serial = TkWlLastInputSerial();

    if (tkWl.activation == NULL || !HasRole(win)) {
	return;
    }
    if (win->activationToken) {
	xdg_activation_token_v1_destroy(win->activationToken);
    }
    win->activationToken = xdg_activation_v1_get_activation_token(
	    tkWl.activation);
    xdg_activation_token_v1_add_listener(win->activationToken,
	    &activationTokenListener, win);
    if (serial && tkWl.seat) {
	xdg_activation_token_v1_set_serial(win->activationToken, serial,
		tkWl.seat);
    }
    xdg_activation_token_v1_set_surface(win->activationToken, win->surface);
    xdg_activation_token_v1_commit(win->activationToken);
}

/*
 *----------------------------------------------------------------------
 *
 * State requests --
 *
 *	Iconify, restore, maximize and fullscreen.  The compositor answers
 *	with a configure event.  Wayland does not tell a client whether it
 *	is iconified.
 *
 *----------------------------------------------------------------------
 */

void
TkWlIconifyWindow(
    TkWlWindow *win)
{
    if (win->frame) {
	libdecor_frame_set_minimized(win->frame);
    } else if (win->xdgToplevel) {
	xdg_toplevel_set_minimized(win->xdgToplevel);
    }
}

void
TkWlRestoreWindow(
    TkWlWindow *win)
{
    if (win->monitor) {
	TkWlSetWindowMonitor(win, NULL, 0, 0, win->width, win->height, 0);
    }
    if (win->maximized) {
	if (win->frame) {
	    libdecor_frame_unset_maximized(win->frame);
	} else if (win->xdgToplevel) {
	    xdg_toplevel_unset_maximized(win->xdgToplevel);
	} else {
	    win->maximized = 0;
	}
    }
}

void
TkWlMaximizeWindow(
    TkWlWindow *win)
{
    if (win->frame) {
	libdecor_frame_set_maximized(win->frame);
    } else if (win->xdgToplevel) {
	xdg_toplevel_set_maximized(win->xdgToplevel);
    } else {
	win->maximized = 1;
    }
}

void
TkWlSetWindowMonitor(
    TkWlWindow *win,
    TkWlOutput *output,
    TCL_UNUSED(int),		/* x */
    TCL_UNUSED(int),		/* y */
    int width,
    int height,
    TCL_UNUSED(int))		/* refreshRate */
{
    if (win->monitor == output) {
	if (output == NULL) {
	    TkWlSetWindowSize(win, width, height);
	}
	return;
    }
    if (win->monitor && win->frame) {
	libdecor_frame_unset_fullscreen(win->frame);
    } else if (win->monitor && win->xdgToplevel) {
	xdg_toplevel_unset_fullscreen(win->xdgToplevel);
    }
    win->monitor = output;
    if (output) {
	if (win->frame) {
	    libdecor_frame_set_fullscreen(win->frame, TkWlOutputProxy(output));
	} else if (win->xdgToplevel) {
	    xdg_toplevel_set_fullscreen(win->xdgToplevel,
		    TkWlOutputProxy(output));
	}
    } else {
	TkWlSetWindowSize(win, width, height);
    }
}

TkWlOutput *
TkWlGetWindowMonitor(
    TkWlWindow *win)
{
    return win->monitor;
}

/*
 *----------------------------------------------------------------------
 *
 * Title and application id --
 *
 *----------------------------------------------------------------------
 */

static void
ReplaceString(
    char **strPtr,
    const char *value)
{
    Tcl_Free(*strPtr);
    *strPtr = NULL;
    if (value) {
	*strPtr = (char *) Tcl_Alloc(strlen(value) + 1);
	strcpy(*strPtr, value);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlSetWindowParent, ApplyParent --
 *
 *	The parent of a toplevel, from "wm transient": the compositor keeps
 *	a dialog above its parent, and a tiling compositor floats it.  The
 *	parent is set again when the window gets its role, and cleared when
 *	the parent is destroyed.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sends set_parent for the xdg_toplevel of the window, if it has one.
 *
 *----------------------------------------------------------------------
 */

static struct xdg_toplevel *
ToplevelOf(
    TkWlWindow *win)
{
    if (win == NULL) {
	return NULL;
    }
    if (win->frame) {
	return libdecor_frame_get_xdg_toplevel(win->frame);
    }
    return win->xdgToplevel;
}

static void
ApplyParent(
    TkWlWindow *win)
{
    if (win->frame) {
	libdecor_frame_set_parent(win->frame,
		win->parent ? win->parent->frame : NULL);
    } else if (win->xdgToplevel) {
	xdg_toplevel_set_parent(win->xdgToplevel, ToplevelOf(win->parent));
    }
}

void
TkWlSetWindowParent(
    TkWlWindow *win,
    TkWlWindow *parent)
{
    if (parent == win) {
	parent = NULL;
    }
    win->parent = parent;
    ApplyParent(win);
}

void
TkWlSetWindowTitle(
    TkWlWindow *win,
    const char *title)
{
    ReplaceString(&win->title, title);
    if (win->frame && title) {
	libdecor_frame_set_title(win->frame, title);
    } else if (win->xdgToplevel && title) {
	xdg_toplevel_set_title(win->xdgToplevel, title);
    }
}

void
TkWlSetWindowAppId(
    TkWlWindow *win,
    const char *appId)
{
    ReplaceString(&win->appId, appId);
    if (win->frame && appId) {
	libdecor_frame_set_app_id(win->frame, appId);
    } else if (win->xdgToplevel && appId) {
	xdg_toplevel_set_app_id(win->xdgToplevel, appId);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * Size --
 *
 *	The size of a window in surface coordinates, the size of its
 *	framebuffer, its scale, and its limits.  On Wayland the compositor
 *	draws no frame for Tk, so the frame size is 0.
 *
 *----------------------------------------------------------------------
 */

void
TkWlGetWindowSize(
    TkWlWindow *win,
    int *widthPtr,
    int *heightPtr)
{
    if (widthPtr) {
	*widthPtr = win->width;
    }
    if (heightPtr) {
	*heightPtr = win->height;
    }
}

void
TkWlSetWindowSize(
    TkWlWindow *win,
    int width,
    int height)
{
    if (win->monitor) {
	return;
    }
    ResizeWindow(win, width, height);
    if (!win->resizable) {
	UpdateSizeLimits(win);
    }
    if (win->frame) {
	struct libdecor_state *state = libdecor_state_new(win->width,
		win->height);

	libdecor_frame_commit(win->frame, state, NULL);
	libdecor_state_free(state);
    }
    if (win->visible && CALLBACK(win, refresh)) {
	win->callbacks->refresh(win);
    }
}

void
TkWlGetFramebufferSize(
    TkWlWindow *win,
    int *widthPtr,
    int *heightPtr)
{
    if (widthPtr) {
	*widthPtr = win->fbWidth;
    }
    if (heightPtr) {
	*heightPtr = win->fbHeight;
    }
}

void
TkWlGetWindowContentScale(
    TkWlWindow *win,
    float *xscale,
    float *yscale)
{
    float scale = WindowScale120(win) / 120.0f;

    if (xscale) {
	*xscale = scale;
    }
    if (yscale) {
	*yscale = scale;
    }
}

void
TkWlGetWindowFrameSize(
    TCL_UNUSED(TkWlWindow *),
    int *left,
    int *top,
    int *right,
    int *bottom)
{
    if (left) {
	*left = 0;
    }
    if (top) {
	*top = 0;
    }
    if (right) {
	*right = 0;
    }
    if (bottom) {
	*bottom = 0;
    }
}

void
TkWlSetWindowSizeLimits(
    TkWlWindow *win,
    int minWidth,
    int minHeight,
    int maxWidth,
    int maxHeight)
{
    win->minWidth = minWidth;
    win->minHeight = minHeight;
    win->maxWidth = maxWidth;
    win->maxHeight = maxHeight;
    UpdateSizeLimits(win);
}

void
TkWlSetWindowAspectRatio(
    TkWlWindow *win,
    int numer,
    int denom)
{
    win->aspectNumer = numer;
    win->aspectDenom = denom;
}

/*
 * Wayland has no opacity for a whole window.
 */

void
TkWlSetWindowOpacity(
    TCL_UNUSED(TkWlWindow *),
    TCL_UNUSED(float))
{
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlGetWindowAttrib, TkWlSetWindowAttrib --
 *
 *	The state of a window.  TKWL_ATTR_FLOATING has no effect: Wayland
 *	has no stacking request for a toplevel.
 *
 * Results:
 *	TkWlGetWindowAttrib gives the value of the attribute.
 *
 * Side effects:
 *	TkWlSetWindowAttrib changes the attribute, and sends the new size
 *	limits or decoration mode to the compositor.
 *
 *----------------------------------------------------------------------
 */

int
TkWlGetWindowAttrib(
    TkWlWindow *win,
    int attrib)
{
    switch (attrib) {
    case TKWL_ATTR_VISIBLE:
	return win->visible;
    case TKWL_ATTR_ICONIFIED:
	return 0;
    case TKWL_ATTR_MAXIMIZED:
	return win->maximized;
    case TKWL_ATTR_RESIZABLE:
	return win->resizable;
    case TKWL_ATTR_DECORATED:
	return win->decorated;
    case TKWL_ATTR_FLOATING:
	return win->floating;
    }
    return 0;
}

void
TkWlSetWindowAttrib(
    TkWlWindow *win,
    int attrib,
    int value)
{
    value = (value != 0);
    switch (attrib) {
    case TKWL_ATTR_RESIZABLE:
	if (win->resizable != value) {
	    win->resizable = value;
	    UpdateSizeLimits(win);
	}
	break;
    case TKWL_ATTR_DECORATED:
	if (win->decorated != value) {
	    win->decorated = value;
	    SetDecorationMode(win);
	}
	break;
    case TKWL_ATTR_FLOATING:
	win->floating = value;
	break;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * Window data --
 *
 *	The close flag, the user pointer, the callbacks, the surface.
 *
 *----------------------------------------------------------------------
 */

int
TkWlWindowShouldClose(
    TkWlWindow *win)
{
    return win->shouldClose;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlWindowIsLive --
 *
 *	Tells whether win is a window that TkWlDestroyWindow has not freed.
 *	A pixmap keeps the window of its drawing, and the window can go
 *	away first, for example when all the windows are destroyed at exit.
 *
 * Results:
 *	1 if the window is in the list of windows, else 0.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

int
TkWlWindowIsLive(
    TkWlWindow *win)
{
    TkWlWindow *w;

    for (w = windowList; w != NULL; w = w->nextPtr) {
	if (w == win) {
	    return 1;
	}
    }
    return 0;
}

void
TkWlSetWindowShouldClose(
    TkWlWindow *win,
    int value)
{
    win->shouldClose = value;
}

void
TkWlSetWindowUserPointer(
    TkWlWindow *win,
    void *pointer)
{
    win->userPointer = pointer;
}

void *
TkWlGetWindowUserPointer(
    TkWlWindow *win)
{
    return win->userPointer;
}

void
TkWlSetWindowCallbacks(
    TkWlWindow *win,
    const TkWlCallbacks *callbacks)
{
    win->callbacks = callbacks;
}

const TkWlCallbacks *
TkWlGetWindowCallbacks(
    TkWlWindow *win)
{
    return win->callbacks;
}

struct wl_surface *
TkWlGetSurface(
    TkWlWindow *win)
{
    return win ? win->surface : NULL;
}

TkWlWindow *
TkWlWindowFromSurface(
    struct wl_surface *surface)
{
    TkWlWindow *win;

    if (surface == NULL) {
	return NULL;
    }
    for (win = windowList; win; win = win->nextPtr) {
	if (win->surface == surface) {
	    return win;
	}
    }
    return NULL;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlGetXdgSurface --
 *
 *	The xdg_surface of a toplevel, as the parent of a popup.
 *
 * Results:
 *	The xdg_surface, or NULL if the window is not mapped: the parent of
 *	an xdg_popup must be mapped.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

struct xdg_surface *
TkWlGetXdgSurface(
    TkWlWindow *win)
{
    if (win == NULL || !win->visible || !win->presented) {
	return NULL;
    }
    if (win->xdgSurface) {
	return win->xdgSurface;
    }
    if (win->frame) {
	return libdecor_frame_get_xdg_surface(win->frame);
    }
    return NULL;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlMakeContextCurrent, TkWlSwapBuffers --
 *
 *	The current context and the swap of the buffers, with the device.
 *	A swap commits the surface.
 *
 *----------------------------------------------------------------------
 */

void
TkWlMakeContextCurrent(
    TkWlWindow *win)
{
    if (tkWlDevice == NULL) {
	return;
    }
    tkWlDevice->makeCurrent(win);
    currentWindow = win;
}

TkWlWindow *
TkWlGetCurrentContext(void)
{
    return currentWindow;
}

void
TkWlSwapBuffers(
    TkWlWindow *win)
{
    TkWlRequestFrame(win);
    TkWlApplyBufferScale(win);
    tkWlDevice->swapWindow(win);
    TkWlNoteCommit(win);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlApplyBufferScale --
 *
 *	Gives the surface the buffer scale of the window.  A device calls
 *	it before it attaches a new buffer, so that the scale and a buffer
 *	of the new size go in the same commit.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	May set the buffer scale of the surface.
 *
 *----------------------------------------------------------------------
 */

void
TkWlApplyBufferScale(
    TkWlWindow *win)
{
    if (win->bufferScaleSent != win->bufferScale
	    && wl_proxy_get_version((struct wl_proxy *) win->surface)
	    >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
	wl_surface_set_buffer_scale(win->surface, win->bufferScale);
	win->bufferScaleSent = win->bufferScale;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlRequestFrame, TkWlFramePending --
 *
 *	Frame pacing.  Before a present, Tk asks for a frame callback on
 *	the commit of the present.  The compositor calls it back when it is
 *	a good time to draw the next frame: after it showed the frame, or
 *	never while the window is hidden.  Until then Tk draws into the
 *	backing store, and the redraws and their damage add up for the
 *	next present.  TkWlFramePending tells whether that callback is
 *	still to come, for at most one second.  The callback arrives on the socket of the
 *	connection, which wakes the notifier, so Tk does not poll for it.
 *
 *----------------------------------------------------------------------
 */

static void
FrameDone(
    void *data,
    struct wl_callback *callback,
    TCL_UNUSED(uint32_t))	/* time */
{
    TkWlWindow *win = (TkWlWindow *) data;

    wl_callback_destroy(callback);
    if (win->frameCallback == callback) {
	win->frameCallback = NULL;
    }
}

static const struct wl_callback_listener frameListener = {
    FrameDone
};

void
TkWlRequestFrame(
    TkWlWindow *win)
{
    if (win == NULL || win->surface == NULL) {
	return;
    }
    if (win->frameCallback) {
	if (TkWlFramePending(win)) {
	    return;
	}

	/* An old callback: ask again on this commit. */
	wl_callback_destroy(win->frameCallback);
    }
    win->frameCallback = wl_surface_frame(win->surface);
    wl_callback_add_listener(win->frameCallback, &frameListener, win);
    win->frameTime = TkWlGetTime();
}

int
TkWlFramePending(
    TkWlWindow *win)
{
    if (win == NULL || win->frameCallback == NULL) {
	return 0;
    }

    /*
     * A compositor can keep the callback of a window that it does not
     * show, for example on another workspace.  After one second, Tk
     * presents again, so that the window is right when it shows again.
     */

    return TkWlGetTime() - win->frameTime < 1.0;
}

/*
 * Records that the device committed a buffer to the surface of a window, also for
 * a swap with damage outside TkWlSwapBuffers.
 */

void
TkWlNoteCommit(
    TkWlWindow *win)
{
    if (!HasRole(win)) {
	win->hasBuffer = 1;
    } else {
	static int frames = 0;

	if (!win->presented) {
	    TkWlTimeMark("first frame");
	} else if (frames < 30) {
	    TkWlTimeMark("frame");
	}
	frames++;
	TkWlNoteInputCommit();
	win->presented = 1;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlDestroyAllWindows --
 *
 *	Destroys the windows that are left, and closes the device.  Called by
 *	TkWlTerminate before the connection closes.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Destroys each window and closes the device.
 *
 *----------------------------------------------------------------------
 */

void
TkWlDestroyAllWindows(void)
{
    while (windowList) {
	TkWlDestroyWindow(windowList);
    }
    currentWindow = NULL;
    TkWlDeviceTerminate();
}

/*
 *----------------------------------------------------------------------
 *
 * Decorations --
 *
 *	TkWlDecorationsInit opens libdecor if the compositor does not draw
 *	the decorations.  libdecor reads the socket of Tk; its plugin can
 *	have work of its own, which TkWlDecorationsDispatch does after each
 *	read of the events.
 *
 *----------------------------------------------------------------------
 */

static void
LibdecorError(
    TCL_UNUSED(struct libdecor *),
    enum libdecor_error error,
    const char *message)
{
    fprintf(stderr, "libdecor error %d: %s\n", (int) error, message);
}

static struct libdecor_interface libdecorInterface = {
    LibdecorError,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL
};

void
TkWlDecorationsInit(void)
{
    if (tkWl.decorationManager == NULL && tkWl.libdecor == NULL) {
	tkWl.libdecor = libdecor_new(tkWl.display, &libdecorInterface);
    }
}

void
TkWlDecorationsTerminate(void)
{
    if (tkWl.libdecor) {
	libdecor_unref(tkWl.libdecor);
	tkWl.libdecor = NULL;
    }
}

void
TkWlDecorationsDispatch(void)
{
    if (tkWl.libdecor) {
	libdecor_dispatch(tkWl.libdecor, 0);
    }
}

int
TkWlHasServerDecorations(void)
{
    return tkWl.decorationManager != NULL;
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
