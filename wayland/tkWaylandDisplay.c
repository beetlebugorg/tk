/*
 * tkWaylandDisplay.c --
 *
 *	The connection of Tk to the Wayland compositor: the wl_display, the
 *	wl_registry, and the globals that Tk binds from it.  This file also
 *	keeps the list of outputs and pumps the events of the connection for
 *	the notifier of Tk (tkWaylandNotify.c).
 *
 *	Tk binds each global one time, here.  The other files of the port
 *	take the bound objects from the structure tkWl.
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
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "cursor-shape-v1-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <time.h>

TkWlGlobals tkWl;

/*
 * One wl_output of the compositor.
 */

struct TkWlOutput {
    struct wl_output *proxy;
    uint32_t globalName;	/* Name of the wl_output global. */
    int x, y;			/* Position in the compositor space. */
    int widthMM, heightMM;	/* Physical size. */
    TkWlVidMode mode;		/* The current mode. */
    int scale;			/* Integer scale of the output. */
    char *name;			/* wl_output.name (version 4), or make and
				 * model. */
    struct TkWlOutput *nextPtr;
};

static TkWlOutput *outputList = NULL;
static TkWlOutput **outputArray = NULL;
static int outputArraySize = 0;
static struct timespec startTime;

static void	AddOutput(uint32_t name, uint32_t version);
static void	FreeOutput(TkWlOutput *output);

/*
 *----------------------------------------------------------------------
 *
 * WmBasePing --
 *
 *	Answers the ping of xdg_wm_base.  A client that does not answer is
 *	marked as not responding by the compositor.
 *
 *----------------------------------------------------------------------
 */

static void
WmBasePing(
    TCL_UNUSED(void *),
    struct xdg_wm_base *wmBase,
    uint32_t serial)
{
    xdg_wm_base_pong(wmBase, serial);
}

static const struct xdg_wm_base_listener wmBaseListener = {
    WmBasePing
};

/*
 *----------------------------------------------------------------------
 *
 * RegistryGlobal --
 *
 *	Binds the globals that Tk uses.  The version of each bind is the
 *	lowest of the version of the compositor and the version for which
 *	Tk has listeners.
 *
 *----------------------------------------------------------------------
 */

#define MIN(a, b) ((a) < (b) ? (a) : (b))

static void
RegistryGlobal(
    TCL_UNUSED(void *),
    struct wl_registry *registry,
    uint32_t name,
    const char *interface,
    uint32_t version)
{
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
	tkWl.compositor = (struct wl_compositor *) wl_registry_bind(registry,
		name, &wl_compositor_interface, MIN(version, 4));
    } else if (strcmp(interface, wl_subcompositor_interface.name) == 0) {
	tkWl.subcompositor = (struct wl_subcompositor *) wl_registry_bind(
		registry, name, &wl_subcompositor_interface, 1);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
	tkWl.shm = (struct wl_shm *) wl_registry_bind(registry, name,
		&wl_shm_interface, 1);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
	tkWl.wmBase = (struct xdg_wm_base *) wl_registry_bind(registry, name,
		&xdg_wm_base_interface, 1);
	xdg_wm_base_add_listener(tkWl.wmBase, &wmBaseListener, NULL);
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
	if (tkWl.seat == NULL) {
	    tkWl.seatVersion = MIN(version, 8);
	    tkWl.seat = (struct wl_seat *) wl_registry_bind(registry, name,
		    &wl_seat_interface, tkWl.seatVersion);
	}
    } else if (strcmp(interface, wl_output_interface.name) == 0) {
	AddOutput(name, version);
    } else if (strcmp(interface, wp_cursor_shape_manager_v1_interface.name) == 0) {
	tkWl.cursorShapeManager = (struct wp_cursor_shape_manager_v1 *)
		wl_registry_bind(registry, name,
		&wp_cursor_shape_manager_v1_interface, 1);
    } else if (strcmp(interface,
	    wp_fractional_scale_manager_v1_interface.name) == 0) {
	tkWl.fractionalScaleManager = (struct wp_fractional_scale_manager_v1 *)
		wl_registry_bind(registry, name,
		&wp_fractional_scale_manager_v1_interface, 1);
    } else if (strcmp(interface, wp_viewporter_interface.name) == 0) {
	tkWl.viewporter = (struct wp_viewporter *) wl_registry_bind(registry,
		name, &wp_viewporter_interface, 1);
    } else if (strcmp(interface,
	    zxdg_decoration_manager_v1_interface.name) == 0) {
	tkWl.decorationManager = (struct zxdg_decoration_manager_v1 *)
		wl_registry_bind(registry, name,
		&zxdg_decoration_manager_v1_interface, 1);
    } else if (strcmp(interface, xdg_activation_v1_interface.name) == 0) {
	tkWl.activation = (struct xdg_activation_v1 *) wl_registry_bind(
		registry, name, &xdg_activation_v1_interface, 1);
    } else if (strcmp(interface,
	    zwp_text_input_manager_v3_interface.name) == 0) {
	tkWl.textInputManager = (struct zwp_text_input_manager_v3 *)
		wl_registry_bind(registry, name,
		&zwp_text_input_manager_v3_interface, 1);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * RegistryGlobalRemove --
 *
 *	Forgets an output that the compositor removed.  Tk does not expect
 *	the other globals to go away.
 *
 *----------------------------------------------------------------------
 */

static void
RegistryGlobalRemove(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_registry *),
    uint32_t name)
{
    TkWlOutput *prevPtr = NULL, *outPtr;

    for (outPtr = outputList; outPtr != NULL; outPtr = outPtr->nextPtr) {
	if (outPtr->globalName == name) {
	    if (prevPtr) {
		prevPtr->nextPtr = outPtr->nextPtr;
	    } else {
		outputList = outPtr->nextPtr;
	    }
	    FreeOutput(outPtr);
	    TkWlOutputScaleChanged();
	    return;
	}
	prevPtr = outPtr;
    }
}

static const struct wl_registry_listener registryListener = {
    RegistryGlobal,
    RegistryGlobalRemove
};

/*
 *----------------------------------------------------------------------
 *
 * Output listener --
 *
 *	Records the geometry, the current mode, the scale and the name of
 *	an output.
 *
 *----------------------------------------------------------------------
 */

static void
OutputGeometry(
    void *data,
    TCL_UNUSED(struct wl_output *),
    int32_t x,
    int32_t y,
    int32_t physicalWidth,
    int32_t physicalHeight,
    TCL_UNUSED(int32_t),	/* subpixel */
    const char *make,
    const char *model,
    TCL_UNUSED(int32_t))	/* transform */
{
    TkWlOutput *outPtr = (TkWlOutput *) data;

    outPtr->x = x;
    outPtr->y = y;
    outPtr->widthMM = physicalWidth;
    outPtr->heightMM = physicalHeight;
    if (outPtr->name == NULL && (make || model)) {
	size_t len = (make ? strlen(make) : 0) + (model ? strlen(model) : 0)
		+ 2;

	outPtr->name = (char *) Tcl_Alloc(len);
	snprintf(outPtr->name, len, "%s %s", make ? make : "",
		model ? model : "");
    }
}

static void
OutputMode(
    void *data,
    TCL_UNUSED(struct wl_output *),
    uint32_t flags,
    int32_t width,
    int32_t height,
    int32_t refresh)
{
    TkWlOutput *outPtr = (TkWlOutput *) data;

    if (flags & WL_OUTPUT_MODE_CURRENT) {
	outPtr->mode.width = width;
	outPtr->mode.height = height;
	outPtr->mode.refreshRate = (refresh + 500) / 1000;
    }
}

static void
OutputDone(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_output *))
{
}

static void
OutputScale(
    void *data,
    TCL_UNUSED(struct wl_output *),
    int32_t factor)
{
    TkWlOutput *outPtr = (TkWlOutput *) data;

    if (factor > 0 && factor != outPtr->scale) {
	outPtr->scale = factor;
	TkWlOutputScaleChanged();
    }
}

static void
OutputName(
    void *data,
    TCL_UNUSED(struct wl_output *),
    const char *name)
{
    TkWlOutput *outPtr = (TkWlOutput *) data;

    if (outPtr->name) {
	Tcl_Free(outPtr->name);
    }
    outPtr->name = (char *) Tcl_Alloc(strlen(name) + 1);
    strcpy(outPtr->name, name);
}

static void
OutputDescription(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_output *),
    TCL_UNUSED(const char *))
{
}

static const struct wl_output_listener outputListener = {
    OutputGeometry,
    OutputMode,
    OutputDone,
    OutputScale,
    OutputName,
    OutputDescription
};

/*
 *----------------------------------------------------------------------
 *
 * AddOutput, FreeOutput --
 *
 *	Bind a wl_output global and append it to the list of outputs; free
 *	one.  The first output in the list is the primary output.
 *
 *----------------------------------------------------------------------
 */

static void
AddOutput(
    uint32_t name,
    uint32_t version)
{
    TkWlOutput *outPtr = (TkWlOutput *) Tcl_Alloc(sizeof(TkWlOutput));
    TkWlOutput **tailPtr = &outputList;

    memset(outPtr, 0, sizeof(TkWlOutput));
    outPtr->globalName = name;
    outPtr->scale = 1;
    outPtr->proxy = (struct wl_output *) wl_registry_bind(tkWl.registry,
	    name, &wl_output_interface, MIN(version, 4));
    wl_output_add_listener(outPtr->proxy, &outputListener, outPtr);
    while (*tailPtr) {
	tailPtr = &(*tailPtr)->nextPtr;
    }
    *tailPtr = outPtr;
}

static void
FreeOutput(
    TkWlOutput *outPtr)
{
    if (wl_proxy_get_version((struct wl_proxy *) outPtr->proxy)
	    >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
	wl_output_release(outPtr->proxy);
    } else {
	wl_output_destroy(outPtr->proxy);
    }
    if (outPtr->name) {
	Tcl_Free(outPtr->name);
    }
    Tcl_Free(outPtr);
}

/*
 *----------------------------------------------------------------------
 *
 * Output queries --
 *
 *	The outputs as monitors: the list, the primary one, and their
 *	properties.  A NULL output gives zeros.
 *
 *----------------------------------------------------------------------
 */

TkWlOutput **
TkWlGetMonitors(
    int *countPtr)
{
    int count = 0;
    TkWlOutput *outPtr;

    for (outPtr = outputList; outPtr; outPtr = outPtr->nextPtr) {
	count++;
    }
    if (count > outputArraySize) {
	outputArray = (TkWlOutput **) Tcl_Realloc(outputArray,
		count * sizeof(TkWlOutput *));
	outputArraySize = count;
    }
    count = 0;
    for (outPtr = outputList; outPtr; outPtr = outPtr->nextPtr) {
	outputArray[count++] = outPtr;
    }
    *countPtr = count;
    return outputArray;
}

TkWlOutput *
TkWlGetPrimaryMonitor(void)
{
    return outputList;
}

const char *
TkWlGetMonitorName(
    TkWlOutput *output)
{
    return output ? output->name : NULL;
}

const TkWlVidMode *
TkWlGetVideoMode(
    TkWlOutput *output)
{
    return output ? &output->mode : NULL;
}

void
TkWlGetMonitorPhysicalSize(
    TkWlOutput *output,
    int *widthMM,
    int *heightMM)
{
    if (widthMM) {
	*widthMM = output ? output->widthMM : 0;
    }
    if (heightMM) {
	*heightMM = output ? output->heightMM : 0;
    }
}

void
TkWlGetMonitorPos(
    TkWlOutput *output,
    int *xPtr,
    int *yPtr)
{
    if (xPtr) {
	*xPtr = output ? output->x : 0;
    }
    if (yPtr) {
	*yPtr = output ? output->y : 0;
    }
}

/*
 * Wayland does not tell a client the work area of an output.  This gives
 * the whole output, in the units of its mode.
 */

void
TkWlGetMonitorWorkarea(
    TkWlOutput *output,
    int *xPtr,
    int *yPtr,
    int *widthPtr,
    int *heightPtr)
{
    TkWlGetMonitorPos(output, xPtr, yPtr);
    if (widthPtr) {
	*widthPtr = output ? output->mode.width : 0;
    }
    if (heightPtr) {
	*heightPtr = output ? output->mode.height : 0;
    }
}

void
TkWlGetMonitorContentScale(
    TkWlOutput *output,
    float *xscale,
    float *yscale)
{
    float scale = output ? (float) output->scale : 1.0f;

    if (xscale) {
	*xscale = scale;
    }
    if (yscale) {
	*yscale = scale;
    }
}

TkWlOutput *
TkWlOutputFromProxy(
    struct wl_output *proxy)
{
    TkWlOutput *outPtr;

    for (outPtr = outputList; outPtr; outPtr = outPtr->nextPtr) {
	if (outPtr->proxy == proxy) {
	    return outPtr;
	}
    }
    return NULL;
}

struct wl_output *
TkWlOutputProxy(
    TkWlOutput *output)
{
    return output ? output->proxy : NULL;
}

int
TkWlOutputScale(
    TkWlOutput *output)
{
    return output ? output->scale : 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlInit --
 *
 *	Connects to the compositor, binds the globals, and waits until the
 *	outputs have sent their properties.
 *
 * Results:
 *	1 on success.  0 if there is no compositor, or if the compositor
 *	lacks wl_compositor or xdg_wm_base.
 *
 * Side effects:
 *	Opens the connection.
 *
 *----------------------------------------------------------------------
 */

int
TkWlInit(void)
{
    if (tkWl.display) {
	return 1;
    }
    clock_gettime(CLOCK_MONOTONIC, &startTime);
    tkWl.display = wl_display_connect(NULL);
    if (tkWl.display == NULL) {
	return 0;
    }
    tkWl.registry = wl_display_get_registry(tkWl.display);
    wl_registry_add_listener(tkWl.registry, &registryListener, NULL);

    /*
     * The first roundtrip gives the globals, the second one the first
     * events of the bound objects (outputs, seat capabilities, keymap).
     */

    wl_display_roundtrip(tkWl.display);
    wl_display_roundtrip(tkWl.display);
    if (tkWl.compositor == NULL || tkWl.wmBase == NULL) {
	TkWlTerminate();
	return 0;
    }
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlTerminate --
 *
 *	Destroys the bound globals and closes the connection.  All windows
 *	must be destroyed before.
 *
 *----------------------------------------------------------------------
 */

void
TkWlTerminate(void)
{
    if (tkWl.display == NULL) {
	return;
    }
    while (outputList) {
	TkWlOutput *outPtr = outputList;

	outputList = outPtr->nextPtr;
	FreeOutput(outPtr);
    }
    if (outputArray) {
	Tcl_Free(outputArray);
	outputArray = NULL;
	outputArraySize = 0;
    }
    if (tkWl.textInputManager) {
	zwp_text_input_manager_v3_destroy(tkWl.textInputManager);
    }
    if (tkWl.activation) {
	xdg_activation_v1_destroy(tkWl.activation);
    }
    if (tkWl.decorationManager) {
	zxdg_decoration_manager_v1_destroy(tkWl.decorationManager);
    }
    if (tkWl.viewporter) {
	wp_viewporter_destroy(tkWl.viewporter);
    }
    if (tkWl.fractionalScaleManager) {
	wp_fractional_scale_manager_v1_destroy(tkWl.fractionalScaleManager);
    }
    if (tkWl.cursorShapeManager) {
	wp_cursor_shape_manager_v1_destroy(tkWl.cursorShapeManager);
    }
    if (tkWl.seat) {
	if (tkWl.seatVersion >= WL_SEAT_RELEASE_SINCE_VERSION) {
	    wl_seat_release(tkWl.seat);
	} else {
	    wl_seat_destroy(tkWl.seat);
	}
    }
    if (tkWl.wmBase) {
	xdg_wm_base_destroy(tkWl.wmBase);
    }
    if (tkWl.shm) {
	wl_shm_destroy(tkWl.shm);
    }
    if (tkWl.subcompositor) {
	wl_subcompositor_destroy(tkWl.subcompositor);
    }
    if (tkWl.compositor) {
	wl_compositor_destroy(tkWl.compositor);
    }
    wl_registry_destroy(tkWl.registry);
    wl_display_flush(tkWl.display);
    wl_display_disconnect(tkWl.display);
    memset(&tkWl, 0, sizeof(tkWl));
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlGetDisplay, TkWlGetTime --
 *
 *	The connection (NULL before TkWlInit), and the seconds since
 *	TkWlInit on the monotonic clock.
 *
 *----------------------------------------------------------------------
 */

struct wl_display *
TkWlGetDisplay(void)
{
    return tkWl.display;
}

double
TkWlGetTime(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double) (now.tv_sec - startTime.tv_sec)
	    + (now.tv_nsec - startTime.tv_nsec) / 1e9;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlFlush --
 *
 *	Sends the requests in the buffer of the connection.
 *
 * Results:
 *	0 if the socket was full and some requests are still in the buffer,
 *	1 otherwise.
 *
 *----------------------------------------------------------------------
 */

int
TkWlFlush(void)
{
    if (tkWl.display == NULL) {
	return 1;
    }
    return wl_display_flush(tkWl.display) >= 0 || errno != EAGAIN;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlPollEvents --
 *
 *	Reads the events that are on the socket, without a wait, and
 *	dispatches all events of the default queue.  This calls the
 *	listeners of Tk, which queue X events.
 *
 *	The read follows the protocol of libwayland for a client that
 *	shares the socket with other readers (the clipboard reads on a
 *	queue of its own): prepare_read, then read_events or cancel_read.
 *
 * Side effects:
 *	Any listener can run.  A fatal error of the connection ends the
 *	process, as the loss of the X server does on X11.
 *
 *----------------------------------------------------------------------
 */

void
TkWlPollEvents(void)
{
    struct wl_display *display = tkWl.display;
    struct pollfd pfd;

    if (display == NULL) {
	return;
    }
    while (wl_display_prepare_read(display) != 0) {
	wl_display_dispatch_pending(display);
    }
    TkWlFlush();
    pfd.fd = wl_display_get_fd(display);
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
	wl_display_read_events(display);
    } else {
	wl_display_cancel_read(display);
    }
    wl_display_dispatch_pending(display);
    if (wl_display_get_error(display)) {
	Tcl_Panic("lost the connection to the Wayland compositor: %s",
		strerror(wl_display_get_error(display)));
    }
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
