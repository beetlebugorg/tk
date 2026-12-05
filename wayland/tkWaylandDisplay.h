/*
 * tkWaylandDisplay.h --
 *
 *	Declarations of the Wayland client of Tk: the connection to the
 *	compositor (tkWaylandDisplay.c) and the toplevel surfaces with their
 *	outputs (tkWaylandSurface.c).  Tk talks to the compositor with
 *	libwayland-client directly.
 *
 *	The functions have the shape of the calls that the port made to
 *	GLFW before, so that the window and event code of the port kept its
 *	logic: a TkWlWindow is a toplevel surface with its own GL context,
 *	and the input of the seat reaches Tk through one table of callbacks
 *	for each window.
 *
 * Copyright © 2026 Kevin Walzer
 * Copyright © 2026 Marc Culler
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#ifndef _TKWAYLANDDISPLAY_H
#define _TKWAYLANDDISPLAY_H

#include <wayland-client.h>

typedef struct TkWlWindow TkWlWindow;
typedef struct TkWlOutput TkWlOutput;
typedef struct TkWlCursor TkWlCursor;

/*
 * A toplevel window.  Only the client (tkWaylandDisplay.c and
 * tkWaylandSurface.c) uses the fields.
 */

#define TKWL_MAX_SURFACE_OUTPUTS 8

struct TkWlWindow {
    struct wl_surface *surface;
    struct xdg_surface *xdgSurface;
    struct xdg_toplevel *xdgToplevel;
    struct zxdg_toplevel_decoration_v1 *decoration;
    struct libdecor_frame *frame;	/* Used in place of the xdg objects
				 * when libdecor decorates the window. */
    struct xdg_activation_token_v1 *activationToken;
    void *output;		/* The output of the device: see
				 * tkWaylandRender.h. */
    int width, height;		/* Size in surface coordinates. */
    int fbWidth, fbHeight;	/* Size of the framebuffer in pixels. */
    int bufferScale;		/* Integer scale of the buffer. */
    int bufferScaleSent;	/* The buffer scale that the surface has. */
    struct wp_viewport *viewport;
    struct wp_fractional_scale_v1 *fractionalScale;
    int scale120;		/* Preferred fractional scale times 120,
				 * or 0 before the compositor sent one. */
    char *title;
    char *appId;
    struct TkWlWindow *parent;	/* The window of "wm transient", or NULL. */
    struct TkWlWindow *scaleParent;
				/* A hidden window that draws for a popup
				 * takes the scale of this window, or NULL. */
    int minWidth, minHeight;	/* Size limits, or TKWL_DONT_CARE. */
    int maxWidth, maxHeight;
    int aspectNumer, aspectDenom;
    int visible;		/* Configured and not hidden. */
    int maximized;
    int fullscreen;
    int resizable;
    int decorated;
    int floating;
    int shouldClose;
    int presented;		/* A buffer was committed since the window
				 * got its role: it is mapped. */
    int hasBuffer;		/* A buffer was committed while the
				 * surface had no role. */
    int pendingWidth, pendingHeight;
    int pendingMaximized, pendingFullscreen;
    TkWlOutput *monitor;	/* Output of the fullscreen state. */
    struct wl_output *outputs[TKWL_MAX_SURFACE_OUTPUTS];
    int numOutputs;		/* Outputs that the surface is on. */
    double cursorX, cursorY;	/* Last pointer position on the window. */
    TkWlCursor *cursor;		/* Cursor of the window, or NULL. */
    void *userPointer;
    const struct TkWlCallbacks *callbacks;
    struct wl_callback *frameCallback;
				/* wl_surface.frame of the last present,
				 * until the compositor says that it is a
				 * good time to draw the next frame. */
    double frameTime;		/* TkWlGetTime of the frame request. */
    struct TkWlWindow *nextPtr;
};

/*
 * Actions of keys and buttons.
 */

#define TKWL_RELEASE		0
#define TKWL_PRESS		1
#define TKWL_REPEAT		2

/*
 * Modifier bits of the key and button callbacks.
 */

#define TKWL_MOD_SHIFT		0x0001
#define TKWL_MOD_CONTROL	0x0002
#define TKWL_MOD_ALT		0x0004
#define TKWL_MOD_SUPER		0x0008
#define TKWL_MOD_CAPS_LOCK	0x0010
#define TKWL_MOD_NUM_LOCK	0x0020

/*
 * Pointer buttons: the evdev code minus BTN_LEFT.
 */

#define TKWL_BUTTON_LEFT	0
#define TKWL_BUTTON_RIGHT	1
#define TKWL_BUTTON_MIDDLE	2
#define TKWL_BUTTON_4		3	/* BTN_SIDE, "back". */
#define TKWL_BUTTON_5		4	/* BTN_EXTRA, "forward". */

/*
 * Attributes of a window for TkWlGetWindowAttrib and TkWlSetWindowAttrib.
 */

#define TKWL_ATTR_VISIBLE	1
#define TKWL_ATTR_ICONIFIED	2
#define TKWL_ATTR_MAXIMIZED	3
#define TKWL_ATTR_RESIZABLE	4
#define TKWL_ATTR_DECORATED	5
#define TKWL_ATTR_FLOATING	6

#define TKWL_DONT_CARE		(-1)

/*
 * Standard cursor shapes.  The values are the shapes of
 * wp_cursor_shape_device_v1.
 */

#define TKWL_CURSOR_ARROW	1	/* default */
#define TKWL_CURSOR_POINTER	4	/* pointer (a hand) */
#define TKWL_CURSOR_CROSSHAIR	8	/* crosshair */
#define TKWL_CURSOR_IBEAM	9	/* text */
#define TKWL_CURSOR_RESIZE_ALL	13	/* move */
#define TKWL_CURSOR_RESIZE_EW	26	/* ew-resize */
#define TKWL_CURSOR_RESIZE_NS	27	/* ns-resize */
#define TKWL_CURSOR_RESIZE_NESW	28	/* nesw-resize */
#define TKWL_CURSOR_RESIZE_NWSE	29	/* nwse-resize */

/*
 * The callbacks of a window.  Each one can be NULL.  The coordinates of the
 * pointer are in surface coordinates (logical pixels).
 */

typedef struct TkWlCallbacks {
    void (*close)(TkWlWindow *window);
    void (*framebufferSize)(TkWlWindow *window, int width, int height);
    void (*focus)(TkWlWindow *window, int focused);
    void (*iconify)(TkWlWindow *window, int iconified);
    void (*maximize)(TkWlWindow *window, int maximized);
    void (*refresh)(TkWlWindow *window);
    void (*cursorEnter)(TkWlWindow *window, int entered);
    void (*cursorPos)(TkWlWindow *window, double x, double y);
    void (*mouseButton)(TkWlWindow *window, int button, int action,
	    int mods);
    void (*scroll)(TkWlWindow *window, double xoffset, double yoffset);
    void (*key)(TkWlWindow *window, int key, int scancode, int action,
	    int mods);
    void (*character)(TkWlWindow *window, unsigned int codepoint);
} TkWlCallbacks;

/*
 * An image for TkWlCreateCursor: 8-bit RGBA rows, not premultiplied.
 */

typedef struct TkWlImage {
    int width;
    int height;
    unsigned char *pixels;
} TkWlImage;

/*
 * The mode of an output, in buffer pixels.
 */

typedef struct TkWlVidMode {
    int width;
    int height;
    int refreshRate;		/* Hz. */
} TkWlVidMode;

/*
 * The connection and its globals (tkWaylandDisplay.c).
 */

MODULE_SCOPE int	TkWlInit(void);
MODULE_SCOPE void	TkWlTerminate(void);
MODULE_SCOPE struct wl_display *TkWlGetDisplay(void);
MODULE_SCOPE double	TkWlGetTime(void);
MODULE_SCOPE void	TkWlPollEvents(void);
MODULE_SCOPE int	TkWlFlush(void);
MODULE_SCOPE int	TkWlHasServerDecorations(void);
MODULE_SCOPE void	TkWlDecorationsInit(void);
MODULE_SCOPE void	TkWlDecorationsTerminate(void);
MODULE_SCOPE void	TkWlDecorationsDispatch(void);

/*
 * The globals that the compositor offers.  NULL if it does not offer one.
 */

typedef struct TkWlGlobals {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_subcompositor *subcompositor;
    struct wl_shm *shm;
    struct xdg_wm_base *wmBase;
    struct wl_seat *seat;
    uint32_t seatVersion;
    struct wp_cursor_shape_manager_v1 *cursorShapeManager;
    struct wp_fractional_scale_manager_v1 *fractionalScaleManager;
    struct wp_viewporter *viewporter;
    struct zxdg_decoration_manager_v1 *decorationManager;
    struct xdg_activation_v1 *activation;
    struct zwp_text_input_manager_v3 *textInputManager;
    struct libdecor *libdecor;	/* Client-side decorations, used when
				 * there is no decorationManager. */
    struct wl_event_queue *popupQueue;
				/* Queue of the xdg objects of the popups,
				 * so that a popup can wait for its
				 * configure with no dispatch of the input
				 * of the windows. */
} TkWlGlobals;

MODULE_SCOPE TkWlGlobals tkWl;

/*
 * Outputs.
 */

MODULE_SCOPE TkWlOutput **TkWlGetMonitors(int *countPtr);
MODULE_SCOPE TkWlOutput *TkWlGetPrimaryMonitor(void);
MODULE_SCOPE const char *TkWlGetMonitorName(TkWlOutput *output);
MODULE_SCOPE const TkWlVidMode *TkWlGetVideoMode(TkWlOutput *output);
MODULE_SCOPE void	TkWlGetMonitorPhysicalSize(TkWlOutput *output,
			    int *widthMM, int *heightMM);
MODULE_SCOPE void	TkWlGetMonitorPos(TkWlOutput *output, int *xPtr,
			    int *yPtr);
MODULE_SCOPE void	TkWlGetMonitorWorkarea(TkWlOutput *output, int *xPtr,
			    int *yPtr, int *widthPtr, int *heightPtr);
MODULE_SCOPE void	TkWlGetMonitorContentScale(TkWlOutput *output,
			    float *xscale, float *yscale);
MODULE_SCOPE TkWlOutput *TkWlOutputFromProxy(struct wl_output *proxy);
MODULE_SCOPE struct wl_output *TkWlOutputProxy(TkWlOutput *output);
MODULE_SCOPE int	TkWlOutputScale(TkWlOutput *output);

/*
 * The seat (tkWaylandDisplay.c).
 */

MODULE_SCOPE void	TkWlGetCursorPos(TkWlWindow *window, double *xPtr,
			    double *yPtr);
MODULE_SCOPE TkWlCursor *TkWlCreateStandardCursor(int shape);
MODULE_SCOPE TkWlCursor *TkWlCreateCursor(const TkWlImage *image,
			    int xhot, int yhot);
MODULE_SCOPE void	TkWlDestroyCursor(TkWlCursor *cursor);
MODULE_SCOPE void	TkWlSetCursor(TkWlWindow *window, TkWlCursor *cursor);
MODULE_SCOPE void	TkWlApplyCursor(TkWlWindow *window);
MODULE_SCOPE void	TkWlCursorsReleasePointer(void);
MODULE_SCOPE void	TkWlSeatInit(void);
MODULE_SCOPE void	TkWlSeatTerminate(void);
MODULE_SCOPE void	TkWlSeatForgetWindow(TkWlWindow *window);
MODULE_SCOPE uint32_t	TkWlLastInputSerial(void);
MODULE_SCOPE uint32_t	TkWlPopupGrabSerial(void);
MODULE_SCOPE void	TkWlAddPopupSurface(struct wl_surface *surface,
			    TkWlWindow *window, int x, int y);
MODULE_SCOPE void	TkWlMovePopupSurface(struct wl_surface *surface,
			    int x, int y);
MODULE_SCOPE void	TkWlRemovePopupSurface(struct wl_surface *surface);

/*
 * Windows (tkWaylandSurface.c).
 */

MODULE_SCOPE TkWlWindow *TkWlCreateWindow(int width, int height,
			    const char *title, const char *appId,
			    TkWlWindow *share);
MODULE_SCOPE void	TkWlDestroyWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlShowWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlHideWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlFocusWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlIconifyWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlRestoreWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlMaximizeWindow(TkWlWindow *window);
MODULE_SCOPE void	TkWlSetWindowMonitor(TkWlWindow *window,
			    TkWlOutput *output, int x, int y, int width,
			    int height, int refreshRate);
MODULE_SCOPE TkWlOutput *TkWlGetWindowMonitor(TkWlWindow *window);
MODULE_SCOPE int	TkWlTestSetWindowScale(TkWlWindow *window,
			    int scale120);
MODULE_SCOPE void	TkWlSetWindowScaleParent(TkWlWindow *window,
			    TkWlWindow *parent);
MODULE_SCOPE void	TkWlApplyBufferScale(TkWlWindow *window);
MODULE_SCOPE void	TkWlSetWindowParent(TkWlWindow *window,
			    TkWlWindow *parent);
MODULE_SCOPE void	TkWlSetWindowTitle(TkWlWindow *window,
			    const char *title);
MODULE_SCOPE void	TkWlSetWindowAppId(TkWlWindow *window,
			    const char *appId);
MODULE_SCOPE void	TkWlGetWindowSize(TkWlWindow *window, int *widthPtr,
			    int *heightPtr);
MODULE_SCOPE void	TkWlSetWindowSize(TkWlWindow *window, int width,
			    int height);
MODULE_SCOPE void	TkWlGetFramebufferSize(TkWlWindow *window,
			    int *widthPtr, int *heightPtr);
MODULE_SCOPE void	TkWlGetWindowContentScale(TkWlWindow *window,
			    float *xscale, float *yscale);
MODULE_SCOPE void	TkWlGetWindowFrameSize(TkWlWindow *window,
			    int *left, int *top, int *right, int *bottom);
MODULE_SCOPE void	TkWlSetWindowSizeLimits(TkWlWindow *window,
			    int minWidth, int minHeight, int maxWidth,
			    int maxHeight);
MODULE_SCOPE void	TkWlSetWindowAspectRatio(TkWlWindow *window,
			    int numer, int denom);
MODULE_SCOPE void	TkWlSetWindowOpacity(TkWlWindow *window,
			    float opacity);
MODULE_SCOPE int	TkWlGetWindowAttrib(TkWlWindow *window, int attrib);
MODULE_SCOPE void	TkWlSetWindowAttrib(TkWlWindow *window, int attrib,
			    int value);
MODULE_SCOPE int	TkWlWindowShouldClose(TkWlWindow *window);
MODULE_SCOPE int	TkWlWindowIsLive(TkWlWindow *window);
MODULE_SCOPE void	TkWlSetWindowShouldClose(TkWlWindow *window,
			    int value);
MODULE_SCOPE void	TkWlSetWindowUserPointer(TkWlWindow *window,
			    void *pointer);
MODULE_SCOPE void *	TkWlGetWindowUserPointer(TkWlWindow *window);
MODULE_SCOPE void	TkWlSetWindowCallbacks(TkWlWindow *window,
			    const TkWlCallbacks *callbacks);
MODULE_SCOPE const TkWlCallbacks *TkWlGetWindowCallbacks(
			    TkWlWindow *window);
MODULE_SCOPE struct wl_surface *TkWlGetSurface(TkWlWindow *window);
MODULE_SCOPE TkWlWindow *TkWlWindowFromSurface(struct wl_surface *surface);
MODULE_SCOPE struct xdg_surface *TkWlGetXdgSurface(TkWlWindow *window);
MODULE_SCOPE void	TkWlOutputScaleChanged(void);

/*
 * The output of a window (tkWaylandSurface.c, tkWaylandRenderGL.c).
 */

MODULE_SCOPE void	TkWlMakeContextCurrent(TkWlWindow *window);
MODULE_SCOPE void	TkWlRequestFrame(TkWlWindow *window);
MODULE_SCOPE int	TkWlFramePending(TkWlWindow *window);
MODULE_SCOPE TkWlWindow *TkWlGetCurrentContext(void);
MODULE_SCOPE void	TkWlSwapBuffers(TkWlWindow *window);
MODULE_SCOPE void	TkWlNoteCommit(TkWlWindow *window);
MODULE_SCOPE void	TkWlDestroyAllWindows(void);

/*
 * Hooks into the keyboard code of Tk (tkWaylandKey.c).
 */

MODULE_SCOPE void	TkWaylandKeySetKeymap(const char *keymap,
			    size_t size);
MODULE_SCOPE struct xkb_state *TkWaylandKeyGetState(void);
MODULE_SCOPE struct xkb_compose_state *TkWaylandKeyGetComposeState(void);

#endif /* _TKWAYLANDDISPLAY_H */
