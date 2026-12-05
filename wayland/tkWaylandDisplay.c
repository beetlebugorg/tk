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

#ifndef _GNU_SOURCE
#define _GNU_SOURCE		/* memfd_create */
#endif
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
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <wayland-cursor.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <poll.h>
#include <string.h>
#include <time.h>

static void	FlushLeave(void);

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
 * Results:
 *	None.
 *
 * Side effects:
 *	Sends the pong.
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
 * Results:
 *	None.
 *
 * Side effects:
 *	Binds the global, adds its listener, and sets the field of tkWl.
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
	    TkWlSeatInit();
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
 * Results:
 *	None.
 *
 * Side effects:
 *	Removes the output from the list of outputs, frees it, and updates
 *	the scale of each window.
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
 * Results:
 *	None.
 *
 * Side effects:
 *	AddOutput binds the wl_output and adds it to the list of outputs.
 *	FreeOutput destroys the proxy and frees the record.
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
    TkWlTimeMark("connect");
    tkWl.display = wl_display_connect(NULL);
    if (tkWl.display == NULL) {
	return 0;
    }
    TkWlTimeMark("connected");
    tkWl.registry = wl_display_get_registry(tkWl.display);
    wl_registry_add_listener(tkWl.registry, &registryListener, NULL);

    /*
     * The first roundtrip gives the globals, the second one the first
     * events of the bound objects (outputs, seat capabilities, keymap).
     */

    wl_display_roundtrip(tkWl.display);
    TkWlTimeMark("roundtrip: globals");
    wl_display_roundtrip(tkWl.display);
    TkWlTimeMark("roundtrip: first events");
    TkWlDevicePrepare();
    if (tkWl.compositor == NULL || tkWl.wmBase == NULL) {
	TkWlTerminate();
	return 0;
    }
    tkWl.popupQueue = wl_display_create_queue(tkWl.display);
    TkWlDecorationsInit();
    TkWlTimeMark("libdecor");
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
 * Results:
 *	None.
 *
 * Side effects:
 *	Destroys the windows, the seat, the outputs, and the globals, and
 *	disconnects from the compositor.
 *
 *----------------------------------------------------------------------
 */

void
TkWlTerminate(void)
{
    if (tkWl.display == NULL) {
	return;
    }
    TkWlDestroyAllWindows();
    TkWlDecorationsTerminate();
    TkWlSeatTerminate();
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
    if (tkWl.popupQueue) {
	wl_event_queue_destroy(tkWl.popupQueue);
    }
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
 * Results:
 *	The connection, or the time in seconds.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

struct wl_display *
TkWlGetDisplay(void)
{
    return tkWl.display;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlTimeMark --
 *
 *	With TK_WAYLAND_DEBUG_TIME in the environment, prints one line
 *	"tkWaylandTime: T ms WHAT" to stderr.  T is the time from the
 *	start of the process.  The start comes from /proc/self/stat, so it
 *	is exact only to one clock tick (10 ms on most systems).  The
 *	steps between two lines are exact.
 *
 *----------------------------------------------------------------------
 */

void
TkWlTimeMark(
    const char *what)
{
    static int on = -1;
    static double start;
    struct timespec now;
    double t;

    if (on < 0) {
	FILE *f;

	on = getenv("TK_WAYLAND_DEBUG_TIME") != NULL;
	start = 0.0;
	f = on ? fopen("/proc/self/stat", "r") : NULL;
	if (f) {
	    char buf[1024];
	    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	    char *p;
	    unsigned long long ticks;
	    int field;

	    buf[n] = '\0';
	    p = strrchr(buf, ')');

	    /* Field 22 is the start time; field 3 follows the ')'. */
	    for (field = 2; p && field < 22; field++) {
		p = strchr(p + 1, ' ');
	    }
	    if (p && sscanf(p + 1, "%llu", &ticks) == 1
		    && sysconf(_SC_CLK_TCK) > 0) {
		start = (double) ticks / sysconf(_SC_CLK_TCK);
	    }
	    fclose(f);
	}
    }
    if (!on) {
	return;
    }
    clock_gettime(CLOCK_BOOTTIME, &now);
    t = now.tv_sec + now.tv_nsec / 1e9 - start;
    fprintf(stderr, "tkWaylandTime: %8.1f ms %s\n", t * 1000.0, what);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlNoteInput, TkWlNoteInputCommit --
 *
 *	With TK_WAYLAND_DEBUG_LATENCY in the environment, the first commit
 *	of a window after a key press or a button press prints one line:
 *	the time from the event (the time of the compositor, in ms of
 *	CLOCK_MONOTONIC) to its receipt and to the commit.
 *
 *----------------------------------------------------------------------
 */

static int latencyDebug = -1;
static int latencyPending = 0;
static uint32_t latencyTime;
static double latencyReceived;
static const char *latencyWhat;

static double
MonotonicMs(void)
{
    struct timespec now;

    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000.0 + now.tv_nsec / 1e6;
}

void
TkWlNoteInput(
    uint32_t time,
    const char *what)
{
    if (latencyDebug < 0) {
	latencyDebug = getenv("TK_WAYLAND_DEBUG_LATENCY") != NULL;
    }
    if (!latencyDebug) {
	return;
    }
    latencyPending = 1;
    latencyTime = time;
    latencyWhat = what;
    latencyReceived = MonotonicMs();
}

void
TkWlNoteInputCommit(void)
{
    double now;

    if (!latencyPending) {
	return;
    }
    latencyPending = 0;
    now = MonotonicMs();
    if (latencyTime == 0) {
	/* No time in the event (a virtual keyboard). */
	fprintf(stderr, "tkWaylandLatency: %s: commit %.1f ms after receipt\n",
		latencyWhat, now - latencyReceived);
    } else {
	fprintf(stderr, "tkWaylandLatency: %s: receipt %.1f ms after the "
		"event, commit %.1f ms after receipt\n", latencyWhat,
		(double) (uint32_t) ((uint32_t) latencyReceived - latencyTime),
		now - latencyReceived);
    }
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
 * Side effects:
 *	Writes requests to the socket.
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
 * Results:
 *	None.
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
    if (tkWl.popupQueue) {
	wl_display_dispatch_queue_pending(display, tkWl.popupQueue);
    }
    TkWlDecorationsDispatch();
    FlushLeave();
    if (wl_display_get_error(display)) {
	Tcl_Panic("lost the connection to the Wayland compositor: %s",
		strerror(wl_display_get_error(display)));
    }
}

/*
 *----------------------------------------------------------------------
 *
 * The seat --
 *
 *	The keyboard and the pointer of the seat feed the callbacks of the
 *	window that has their focus.  The keymap of the compositor goes to
 *	the XKB state of Tk (tkWaylandKey.c), and the modifiers update that
 *	state, so that the keysyms of Tk follow the layout and the
 *	modifiers of the user.
 *
 *	The compositor sends no repeats of a held key.  A Tcl timer makes
 *	them, with the rate and the delay of wl_keyboard.repeat_info.
 *
 *----------------------------------------------------------------------
 */

/*
 * evdev codes of the pointer buttons (linux/input-event-codes.h).
 */

#define TKWL_BTN_LEFT 0x110

static struct {
    struct wl_keyboard *keyboard;
    struct wl_pointer *pointer;
    TkWlWindow *keyboardWin;	/* Window with the keyboard focus. */
    TkWlWindow *pointerWin;	/* Window under the pointer. */
    uint32_t lastSerial;	/* Serial of the last key or button. */
    uint32_t enterSerial;	/* Serial of the last pointer enter. */
    uint32_t pressSerial;	/* Serial of the last key or button press. */
    unsigned buttonsDown;	/* Bit (1 << n) for each held button n. */
    int keysDown;		/* The number of held keys. */
    int pointerDx, pointerDy;	/* Offset of the surface under the pointer
				 * in its window: not 0 on a popup. */
    TkWlWindow *pointerLeft;	/* Window that the pointer left, until the
				 * pointer frame or the end of the
				 * dispatch. */
    TkWlWindow *keyboardLeft;	/* The same for the keyboard focus. */
    int32_t repeatRate;		/* Repeats per second, 0 for none. */
    int32_t repeatDelay;	/* Milliseconds before the first repeat. */
    uint32_t repeatKey;		/* evdev code of the repeating key. */
    Tcl_TimerToken repeatTimer;
    double axis[2];		/* Scroll of the current pointer frame,
				 * from wl_pointer.axis. */
    int32_t axis120[2];		/* The same from axis_value120. */
    int hasAxis, hasAxis120;
} seat;

/*
 * The touch screen.  Tk has no touch events, so the first finger on an
 * empty screen is the pointer with button 1, as an X server makes it: a
 * down is an enter, a motion, and a press; a motion is a motion; an up is
 * a release and a leave.  The other fingers are ignored.  The events of
 * the lead finger wait for wl_touch.frame, and go to Tk as one set.
 */

#define TKWL_TOUCH_DOWN 1
#define TKWL_TOUCH_MOTION 2
#define TKWL_TOUCH_UP 4

static struct {
    struct wl_touch *touch;
    int fingers;		/* The number of fingers down. */
    int lead;			/* 1 while the lead finger is down. */
    int holdsButton;		/* 1 when the lead finger set the bit of
				 * button 1 in seat.buttonsDown: a mouse
				 * did not hold that button already. */
    int32_t leadId;		/* The id of the lead finger. */
    TkWlWindow *win;		/* The window of the lead finger, NULL
				 * when it was destroyed. */
    int dx, dy;			/* Offset of its surface in the window. */
    double x, y;		/* Its last place in the window. */
    unsigned pending;		/* TKWL_TOUCH_* bits of the open frame. */
    uint32_t time;		/* The time of the down of the frame. */
} touch;

/*
 * The surfaces of the popups (tkWaylandPopup.c).  An xdg_popup is a
 * surface of its own, but the window code of Tk sees a popup as a part of
 * the window that posted it, in the coordinates of that window.  So the
 * input on a popup surface goes to that window, with the offset of the
 * popup added.
 */

#define TKWL_MAX_POPUPS 32

static struct {
    struct wl_surface *surface;
    TkWlWindow *win;
    int x, y;
} popupRefs[TKWL_MAX_POPUPS];
static int numPopupRefs = 0;

static void	StopRepeat(void);
static TkWlWindow *ResolveSurface(struct wl_surface *surface, int *dxPtr,
		    int *dyPtr);
static void	CursorsTerminate(void);

/*
 *----------------------------------------------------------------------
 *
 * CurrentMods --
 *
 *	The modifiers of the XKB state of Tk as TKWL_MOD_* bits.
 *
 * Results:
 *	The TKWL_MOD_* bits, or 0 with no XKB state.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

static int
CurrentMods(void)
{
    struct xkb_state *state = TkWaylandKeyGetState();
    int mods = 0;

    if (state == NULL) {
	return 0;
    }
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_SHIFT,
	    XKB_STATE_MODS_EFFECTIVE) > 0) {
	mods |= TKWL_MOD_SHIFT;
    }
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CTRL,
	    XKB_STATE_MODS_EFFECTIVE) > 0) {
	mods |= TKWL_MOD_CONTROL;
    }
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_ALT,
	    XKB_STATE_MODS_EFFECTIVE) > 0) {
	mods |= TKWL_MOD_ALT;
    }
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_LOGO,
	    XKB_STATE_MODS_EFFECTIVE) > 0) {
	mods |= TKWL_MOD_SUPER;
    }
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CAPS,
	    XKB_STATE_MODS_EFFECTIVE) > 0) {
	mods |= TKWL_MOD_CAPS_LOCK;
    }
    if (xkb_state_mod_name_is_active(state, XKB_MOD_NAME_NUM,
	    XKB_STATE_MODS_EFFECTIVE) > 0) {
	mods |= TKWL_MOD_NUM_LOCK;
    }
    return mods;
}

/*
 *----------------------------------------------------------------------
 *
 * KeyText --
 *
 *	The character that a press of a key gives, after the compose
 *	sequences of the locale.  0 for none: a dead key, a key of a
 *	compose sequence that is not complete, a control character, or a
 *	key with Control or Alt.
 *
 * Results:
 *	The Unicode code point, or 0.
 *
 * Side effects:
 *	Feeds the key to the compose state of the locale.
 *
 *----------------------------------------------------------------------
 */

static unsigned int
KeyText(
    uint32_t key,
    int mods)
{
    struct xkb_state *state = TkWaylandKeyGetState();
    struct xkb_compose_state *compose = TkWaylandKeyGetComposeState();
    xkb_keysym_t sym;
    uint32_t codepoint;

    if (state == NULL) {
	return 0;
    }
    sym = xkb_state_key_get_one_sym(state, key + 8);
    if (compose && sym != XKB_KEY_NoSymbol
	    && xkb_compose_state_feed(compose, sym) == XKB_COMPOSE_FEED_ACCEPTED) {
	switch (xkb_compose_state_get_status(compose)) {
	case XKB_COMPOSE_COMPOSING:
	    return 0;
	case XKB_COMPOSE_COMPOSED:
	    sym = xkb_compose_state_get_one_sym(compose);
	    xkb_compose_state_reset(compose);
	    break;
	case XKB_COMPOSE_CANCELLED:
	    xkb_compose_state_reset(compose);
	    return 0;
	case XKB_COMPOSE_NOTHING:
	    break;
	}
    }
    if (mods & (TKWL_MOD_CONTROL | TKWL_MOD_ALT)) {
	return 0;
    }
    codepoint = xkb_keysym_to_utf32(sym);
    if (codepoint < 32 || (codepoint > 126 && codepoint < 160)) {
	return 0;
    }
    return codepoint;
}

/*
 *----------------------------------------------------------------------
 *
 * DeliverKey --
 *
 *	Calls the key callback and, for a press or a repeat, the character
 *	callback of the window with the keyboard focus.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Calls the callbacks of the window, which queue X events.
 *
 *----------------------------------------------------------------------
 */

static void
DeliverKey(
    uint32_t key,
    int action)
{
    TkWlWindow *win = seat.keyboardWin;
    int mods = CurrentMods();

    if (win == NULL) {
	return;
    }
    if (win->callbacks && win->callbacks->key) {
	win->callbacks->key(win, 0, (int) key, action, mods);
    }
    if (action != TKWL_RELEASE && seat.keyboardWin == win) {
	unsigned int codepoint = KeyText(key, mods);

	if (codepoint && win->callbacks && win->callbacks->character) {
	    win->callbacks->character(win, codepoint);
	}
    }
}

/*
 *----------------------------------------------------------------------
 *
 * RepeatProc, StopRepeat --
 *
 *	The timer of the key repeat.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	RepeatProc sends one repeat of the held key and starts the timer
 *	again. StopRepeat stops the timer.
 *
 *----------------------------------------------------------------------
 */

static void
RepeatProc(
    TCL_UNUSED(void *))
{
    seat.repeatTimer = NULL;
    if (seat.keyboardWin == NULL || seat.repeatRate <= 0) {
	return;
    }
    seat.repeatTimer = Tcl_CreateTimerHandler(
	    1000 / seat.repeatRate > 0 ? 1000 / seat.repeatRate : 1,
	    RepeatProc, NULL);
    DeliverKey(seat.repeatKey, TKWL_REPEAT);
}

static void
StopRepeat(void)
{
    if (seat.repeatTimer) {
	Tcl_DeleteTimerHandler(seat.repeatTimer);
	seat.repeatTimer = NULL;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * Keyboard listener --
 *
 *----------------------------------------------------------------------
 */

static void
KeyboardKeymap(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_keyboard *),
    uint32_t format,
    int32_t fd,
    uint32_t size)
{
    char *map;

    if (format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
	map = (char *) mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
	if (map != MAP_FAILED) {
	    TkWaylandKeySetKeymap(map, size);
	    munmap(map, size);
	}
    }
    close(fd);
}

static void
KeyboardEnter(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_keyboard *),
    uint32_t serial,
    struct wl_surface *surface,
    TCL_UNUSED(struct wl_array *))
{
    TkWlWindow *win = ResolveSurface(surface, NULL, NULL);

    if (win == NULL) {
	return;
    }
    seat.lastSerial = serial;
    seat.keyboardWin = win;
    if (seat.keyboardLeft == win) {
	/*
	 * The focus moved between a window and its popup: for Tk the focus
	 * stays on the window.
	 */

	seat.keyboardLeft = NULL;
	return;
    }
    FlushLeave();
    if (win->callbacks && win->callbacks->focus) {
	win->callbacks->focus(win, 1);
    }
}

static void
KeyboardLeave(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_keyboard *),
    TCL_UNUSED(uint32_t),
    TCL_UNUSED(struct wl_surface *))
{
    TkWlWindow *win = seat.keyboardWin;

    StopRepeat();
    seat.keysDown = 0;
    seat.keyboardWin = NULL;
    if (win) {
	seat.keyboardLeft = win;
    }
}

static void
KeyboardKey(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_keyboard *),
    uint32_t serial,
    uint32_t time,
    uint32_t key,
    uint32_t state)
{
    struct xkb_state *xkbState = TkWaylandKeyGetState();
    int action = (state == WL_KEYBOARD_KEY_STATE_PRESSED)
	    ? TKWL_PRESS : TKWL_RELEASE;

    if (action == TKWL_PRESS) {
	TkWlNoteInput(time, "key");
    }

    seat.lastSerial = serial;
    if (action == TKWL_PRESS) {
	seat.pressSerial = serial;
	seat.keysDown++;
    } else if (seat.keysDown > 0) {
	seat.keysDown--;
    }
    if (action == TKWL_PRESS) {
	StopRepeat();
	if (seat.repeatRate > 0 && xkbState && xkb_keymap_key_repeats(
		xkb_state_get_keymap(xkbState), key + 8)) {
	    seat.repeatKey = key;
	    seat.repeatTimer = Tcl_CreateTimerHandler(seat.repeatDelay,
		    RepeatProc, NULL);
	}
    } else if (key == seat.repeatKey) {
	StopRepeat();
    }
    DeliverKey(key, action);
}

static void
KeyboardModifiers(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_keyboard *),
    TCL_UNUSED(uint32_t),	/* serial */
    uint32_t depressed,
    uint32_t latched,
    uint32_t locked,
    uint32_t group)
{
    struct xkb_state *state = TkWaylandKeyGetState();

    if (state) {
	xkb_state_update_mask(state, depressed, latched, locked, 0, 0, group);
    }
}

static void
KeyboardRepeatInfo(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_keyboard *),
    int32_t rate,
    int32_t delay)
{
    seat.repeatRate = rate;
    seat.repeatDelay = delay;
}

static const struct wl_keyboard_listener keyboardListener = {
    KeyboardKeymap,
    KeyboardEnter,
    KeyboardLeave,
    KeyboardKey,
    KeyboardModifiers,
    KeyboardRepeatInfo
};

/*
 *----------------------------------------------------------------------
 *
 * TkWlTestKeyboard --
 *
 *	The test command "testwaylandkeyboard": calls the handlers of the
 *	keyboard events as if the compositor sent them.  OP is "enter" (the
 *	toplevel of TKWIN gets the keyboard), "leave", "press" or "release"
 *	(the key with the evdev code A), "repeat" (the repeat rate A per
 *	second and the delay B in milliseconds), or "state".
 *
 * Results:
 *	For "repeat", the old rate and delay.  For "state", 1 when a key
 *	repeats, then the number of keys down.  Else an empty object.  NULL
 *	for an unknown OP, or a TKWIN with no Wayland window.
 *
 * Side effects:
 *	The effects of the event.
 *
 *----------------------------------------------------------------------
 */

Tcl_Obj *
TkWlTestKeyboard(
    Tk_Window tkwin,
    const char *op,
    int a,
    int b)
{
    Tcl_Obj *elem[2];

    if (strcmp(op, "enter") == 0) {
	TkWlWindow *win;

	while (!Tk_IsTopLevel(tkwin) && Tk_Parent(tkwin) != NULL) {
	    tkwin = Tk_Parent(tkwin);
	}
	win = TkWaylandGetWlWindow((TkWindow *) tkwin);
	if (win == NULL) {
	    return NULL;
	}
	seat.keyboardWin = win;
	seat.keyboardLeft = NULL;
	if (win->callbacks && win->callbacks->focus) {
	    win->callbacks->focus(win, 1);
	}
    } else if (strcmp(op, "leave") == 0) {
	KeyboardLeave(NULL, NULL, 0, NULL);
    } else if (strcmp(op, "press") == 0 || strcmp(op, "release") == 0) {
	KeyboardKey(NULL, NULL, seat.lastSerial, 0, (uint32_t) a,
		op[0] == 'p' ? WL_KEYBOARD_KEY_STATE_PRESSED
		: WL_KEYBOARD_KEY_STATE_RELEASED);
    } else if (strcmp(op, "repeat") == 0) {
	elem[0] = Tcl_NewWideIntObj(seat.repeatRate);
	elem[1] = Tcl_NewWideIntObj(seat.repeatDelay);
	KeyboardRepeatInfo(NULL, NULL, a, b);
	return Tcl_NewListObj(2, elem);
    } else if (strcmp(op, "state") == 0) {
	elem[0] = Tcl_NewWideIntObj(seat.repeatTimer != NULL);
	elem[1] = Tcl_NewWideIntObj(seat.keysDown);
	return Tcl_NewListObj(2, elem);
    } else {
	return NULL;
    }
    return Tcl_NewObj();
}

/*
 *----------------------------------------------------------------------
 *
 * Pointer listener --
 *
 *	The scroll of one frame of the pointer is summed and delivered at
 *	the frame event.  One step of a wheel is 1.0, from axis_value120
 *	when the seat has it, else from 10 units of wl_pointer.axis.  The
 *	signs are those of GLFW: positive is up and left.
 *
 *----------------------------------------------------------------------
 */

static void
DeliverScroll(void)
{
    TkWlWindow *win = seat.pointerWin;
    double dx, dy;

    if (seat.hasAxis120) {
	dx = -seat.axis120[1] / 120.0;
	dy = -seat.axis120[0] / 120.0;
    } else {
	dx = -seat.axis[1] / 10.0;
	dy = -seat.axis[0] / 10.0;
    }
    seat.axis[0] = seat.axis[1] = 0.0;
    seat.axis120[0] = seat.axis120[1] = 0;
    seat.hasAxis = seat.hasAxis120 = 0;
    if (win && (dx != 0.0 || dy != 0.0) && win->callbacks
	    && win->callbacks->scroll) {
	win->callbacks->scroll(win, dx, dy);
    }
}

static void
PointerEnter(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    uint32_t serial,
    struct wl_surface *surface,
    wl_fixed_t sx,
    wl_fixed_t sy)
{
    int dx, dy;
    TkWlWindow *win = ResolveSurface(surface, &dx, &dy);

    seat.enterSerial = serial;
    if (win == NULL) {
	return;
    }
    seat.pointerWin = win;
    seat.pointerDx = dx;
    seat.pointerDy = dy;
    win->cursorX = wl_fixed_to_double(sx) + dx;
    win->cursorY = wl_fixed_to_double(sy) + dy;
    TkWlApplyCursor(win);
    if (seat.pointerLeft == win) {
	/*
	 * The pointer moved between a window and its popup: for Tk it
	 * stays in the window, and only moves.
	 */

	seat.pointerLeft = NULL;
	if (win->callbacks && win->callbacks->cursorPos) {
	    win->callbacks->cursorPos(win, win->cursorX, win->cursorY);
	}
	return;
    }
    FlushLeave();
    if (win->callbacks && win->callbacks->cursorEnter) {
	win->callbacks->cursorEnter(win, 1);
    }
}

static void
PointerLeave(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    TCL_UNUSED(uint32_t),
    struct wl_surface *surface)
{
    TkWlWindow *win = seat.pointerWin;

    /*
     * The surface is NULL when the client destroyed it, for example a
     * popup that closed under the pointer.
     */

    if (win == NULL || (surface != NULL
	    && win != ResolveSurface(surface, NULL, NULL))) {
	return;
    }
    seat.pointerWin = NULL;
    seat.buttonsDown = 0;
    seat.pointerLeft = win;
}

static void
PointerMotion(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    TCL_UNUSED(uint32_t),	/* time */
    wl_fixed_t sx,
    wl_fixed_t sy)
{
    TkWlWindow *win = seat.pointerWin;

    if (win == NULL) {
	return;
    }
    win->cursorX = wl_fixed_to_double(sx) + seat.pointerDx;
    win->cursorY = wl_fixed_to_double(sy) + seat.pointerDy;
    if (win->callbacks && win->callbacks->cursorPos) {
	win->callbacks->cursorPos(win, win->cursorX, win->cursorY);
    }
}

static void
PointerButton(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    uint32_t serial,
    uint32_t time,
    uint32_t button,
    uint32_t state)
{
    TkWlWindow *win = seat.pointerWin;

    if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
	TkWlNoteInput(time, "button");
    }

    seat.lastSerial = serial;
    if (button >= TKWL_BTN_LEFT && button < TKWL_BTN_LEFT + 32) {
	unsigned bit = 1u << (button - TKWL_BTN_LEFT);

	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
	    seat.pressSerial = serial;
	    seat.buttonsDown |= bit;
	} else {
	    seat.buttonsDown &= ~bit;
	}
    }
    if (win == NULL || button < TKWL_BTN_LEFT
	    || button > TKWL_BTN_LEFT + TKWL_BUTTON_5) {
	return;
    }
    if (win->callbacks && win->callbacks->mouseButton) {
	win->callbacks->mouseButton(win, (int) (button - TKWL_BTN_LEFT),
		state == WL_POINTER_BUTTON_STATE_PRESSED
		? TKWL_PRESS : TKWL_RELEASE, CurrentMods());
    }
}

static void
PointerAxis(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    TCL_UNUSED(uint32_t),	/* time */
    uint32_t axis,
    wl_fixed_t value)
{
    if (axis > WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
	return;
    }
    seat.axis[axis] += wl_fixed_to_double(value);
    seat.hasAxis = 1;
    if (tkWl.seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
	DeliverScroll();
    }
}

static void
PointerFrame(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *))
{
    if (seat.hasAxis || seat.hasAxis120) {
	DeliverScroll();
    }
}

static void
PointerAxisSource(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    TCL_UNUSED(uint32_t))
{
}

static void
PointerAxisStop(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    TCL_UNUSED(uint32_t),
    TCL_UNUSED(uint32_t))
{
}

static void
PointerAxisDiscrete(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    TCL_UNUSED(uint32_t),
    TCL_UNUSED(int32_t))
{
}

static void
PointerAxisValue120(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_pointer *),
    uint32_t axis,
    int32_t value120)
{
    if (axis > WL_POINTER_AXIS_HORIZONTAL_SCROLL) {
	return;
    }
    seat.axis120[axis] += value120;
    seat.hasAxis120 = 1;
}

static const struct wl_pointer_listener pointerListener = {
    PointerEnter,
    PointerLeave,
    PointerMotion,
    PointerButton,
    PointerAxis,
    PointerFrame,
    PointerAxisSource,
    PointerAxisStop,
    PointerAxisDiscrete,
    PointerAxisValue120,
    NULL			/* axis_relative_direction: version 9. */
};

/*
 *----------------------------------------------------------------------
 *
 * Touch listener --
 *
 *	Makes the lead finger the pointer (see the struct touch).  A
 *	cancel ends the lead finger with a release and a leave, so a grab
 *	of Tk ends.
 *
 *----------------------------------------------------------------------
 */

static void
TouchDeliver(void)
{
    TkWlWindow *win = touch.win;
    unsigned pending = touch.pending;

    touch.pending = 0;
    if (win == NULL || win->callbacks == NULL) {
	return;
    }
    if (pending & (TKWL_TOUCH_DOWN | TKWL_TOUCH_MOTION)) {
	/*
	 * The enter, the press, and the release read the place of the
	 * cursor of the window.
	 */

	win->cursorX = touch.x;
	win->cursorY = touch.y;
    }
    if (pending & TKWL_TOUCH_DOWN) {
	TkWlNoteInput(touch.time, "button");
	if (seat.pointerWin != win && win->callbacks->cursorEnter) {
	    win->callbacks->cursorEnter(win, 1);
	}
    }
    if (pending & (TKWL_TOUCH_DOWN | TKWL_TOUCH_MOTION)) {
	if (win->callbacks->cursorPos) {
	    win->callbacks->cursorPos(win, touch.x, touch.y);
	}
    }
    if ((pending & TKWL_TOUCH_DOWN) && win->callbacks->mouseButton) {
	win->callbacks->mouseButton(win, 0, TKWL_PRESS, CurrentMods());
    }
    if (pending & TKWL_TOUCH_UP) {
	if (win->callbacks->mouseButton) {
	    win->callbacks->mouseButton(win, 0, TKWL_RELEASE, CurrentMods());
	}
	if (seat.pointerWin != win && win->callbacks->cursorEnter) {
	    win->callbacks->cursorEnter(win, 0);
	}
	touch.win = NULL;
    }
}

/*
 * The end of the lead finger.  It clears the bit of button 1 only when
 * it set it, so a mouse that holds button 1 keeps it.
 */

static void
TouchEndLead(void)
{
    touch.lead = 0;
    if (touch.holdsButton) {
	seat.buttonsDown &= ~1u;
	touch.holdsButton = 0;
    }
    touch.pending |= TKWL_TOUCH_UP;
}

static void
TouchDown(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *),
    uint32_t serial,
    uint32_t time,
    struct wl_surface *surface,
    int32_t id,
    wl_fixed_t sx,
    wl_fixed_t sy)
{
    int dx, dy;
    TkWlWindow *win;

    touch.fingers++;
    seat.lastSerial = serial;
    if (touch.lead || touch.fingers > 1) {
	return;
    }
    win = ResolveSurface(surface, &dx, &dy);
    if (win == NULL) {
	return;
    }

    /*
     * A popup grab and a move of the window can use the serial of a
     * finger.
     */

    seat.pressSerial = serial;
    touch.holdsButton = !(seat.buttonsDown & 1);
    seat.buttonsDown |= 1;
    touch.lead = 1;
    touch.leadId = id;
    touch.win = win;
    touch.dx = dx;
    touch.dy = dy;
    touch.x = wl_fixed_to_double(sx) + dx;
    touch.y = wl_fixed_to_double(sy) + dy;
    touch.time = time;
    touch.pending |= TKWL_TOUCH_DOWN;
}

static void
TouchUp(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *),
    uint32_t serial,
    TCL_UNUSED(uint32_t),	/* time */
    int32_t id)
{
    if (touch.fingers > 0) {
	touch.fingers--;
    }
    seat.lastSerial = serial;
    if (!touch.lead || id != touch.leadId) {
	return;
    }
    TouchEndLead();
}

static void
TouchMotion(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *),
    TCL_UNUSED(uint32_t),	/* time */
    int32_t id,
    wl_fixed_t sx,
    wl_fixed_t sy)
{
    if (!touch.lead || id != touch.leadId) {
	return;
    }
    touch.x = wl_fixed_to_double(sx) + touch.dx;
    touch.y = wl_fixed_to_double(sy) + touch.dy;
    touch.pending |= TKWL_TOUCH_MOTION;
}

static void
TouchFrame(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *))
{
    TouchDeliver();
}

static void
TouchCancel(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *))
{
    /*
     * A cancel comes with no frame: the events of the open frame go to
     * Tk first, then the end of the lead finger.
     */

    if (touch.lead) {
	TouchEndLead();
    }
    TouchDeliver();
    touch.fingers = 0;
}

static void
TouchShape(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *),
    TCL_UNUSED(int32_t),
    TCL_UNUSED(wl_fixed_t),
    TCL_UNUSED(wl_fixed_t))
{
}

static void
TouchOrientation(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_touch *),
    TCL_UNUSED(int32_t),
    TCL_UNUSED(wl_fixed_t))
{
}

static const struct wl_touch_listener touchListener = {
    TouchDown,
    TouchUp,
    TouchMotion,
    TouchFrame,
    TouchCancel,
    TouchShape,			/* Version 6. */
    TouchOrientation		/* Version 6. */
};

/*
 *----------------------------------------------------------------------
 *
 * TkWlTestTouch --
 *
 *	For the test suite: calls the handler of a touch event as if the
 *	compositor sent it.  OP is "down" (finger ID at X, Y in the
 *	toplevel of TKWIN), "motion" (finger ID to X, Y), "up" (finger
 *	ID), "frame", or "cancel".
 *
 * Results:
 *	TCL_OK, or TCL_ERROR for an unknown OP or a TKWIN with no Wayland
 *	window.
 *
 * Side effects:
 *	The effects of the event.
 *
 *----------------------------------------------------------------------
 */

int
TkWlTestTouch(
    Tk_Window tkwin,
    const char *op,
    int id,
    int x,
    int y)
{
    TkWlWindow *win;

    while (!Tk_IsTopLevel(tkwin) && Tk_Parent(tkwin) != NULL) {
	tkwin = Tk_Parent(tkwin);
    }
    win = TkWaylandGetWlWindow((TkWindow *) tkwin);
    if (win == NULL) {
	return TCL_ERROR;
    }
    if (strcmp(op, "down") == 0) {
	TouchDown(NULL, NULL, seat.lastSerial + 1, 0, win->surface, id,
		wl_fixed_from_int(x), wl_fixed_from_int(y));
    } else if (strcmp(op, "motion") == 0) {
	TouchMotion(NULL, NULL, 0, id, wl_fixed_from_int(x),
		wl_fixed_from_int(y));
    } else if (strcmp(op, "up") == 0) {
	TouchUp(NULL, NULL, seat.lastSerial + 1, 0, id);
    } else if (strcmp(op, "frame") == 0) {
	TouchFrame(NULL, NULL);
    } else if (strcmp(op, "cancel") == 0) {
	TouchCancel(NULL, NULL);
    } else {
	return TCL_ERROR;
    }
    return TCL_OK;
}

/*
 *----------------------------------------------------------------------
 *
 * Seat listener --
 *
 *	Creates and releases the keyboard, the pointer, and the touch
 *	screen when the capabilities of the seat change.
 *
 *----------------------------------------------------------------------
 */

static void
ReleaseKeyboard(void)
{
    StopRepeat();
    seat.keyboardWin = NULL;
    if (tkWl.seatVersion >= WL_KEYBOARD_RELEASE_SINCE_VERSION) {
	wl_keyboard_release(seat.keyboard);
    } else {
	wl_keyboard_destroy(seat.keyboard);
    }
    seat.keyboard = NULL;
}

static void
ReleasePointer(void)
{
    seat.pointerWin = NULL;
    TkWlCursorsReleasePointer();
    if (tkWl.seatVersion >= WL_POINTER_RELEASE_SINCE_VERSION) {
	wl_pointer_release(seat.pointer);
    } else {
	wl_pointer_destroy(seat.pointer);
    }
    seat.pointer = NULL;
}

static void
ReleaseTouch(void)
{
    TouchCancel(NULL, touch.touch);
    if (tkWl.seatVersion >= WL_TOUCH_RELEASE_SINCE_VERSION) {
	wl_touch_release(touch.touch);
    } else {
	wl_touch_destroy(touch.touch);
    }
    touch.touch = NULL;
}

static void
SeatCapabilities(
    TCL_UNUSED(void *),
    struct wl_seat *wlSeat,
    uint32_t caps)
{
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && seat.keyboard == NULL) {
	seat.keyboard = wl_seat_get_keyboard(wlSeat);
	wl_keyboard_add_listener(seat.keyboard, &keyboardListener, NULL);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && seat.keyboard) {
	ReleaseKeyboard();
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && seat.pointer == NULL) {
	seat.pointer = wl_seat_get_pointer(wlSeat);
	wl_pointer_add_listener(seat.pointer, &pointerListener, NULL);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && seat.pointer) {
	ReleasePointer();
    }
    if ((caps & WL_SEAT_CAPABILITY_TOUCH) && touch.touch == NULL) {
	touch.touch = wl_seat_get_touch(wlSeat);
	wl_touch_add_listener(touch.touch, &touchListener, NULL);
    } else if (!(caps & WL_SEAT_CAPABILITY_TOUCH) && touch.touch) {
	ReleaseTouch();
    }
}

static void
SeatName(
    TCL_UNUSED(void *),
    TCL_UNUSED(struct wl_seat *),
    TCL_UNUSED(const char *))
{
}

static const struct wl_seat_listener seatListener = {
    SeatCapabilities,
    SeatName
};

void
TkWlSeatInit(void)
{
    wl_seat_add_listener(tkWl.seat, &seatListener, NULL);
}

void
TkWlSeatTerminate(void)
{
    if (seat.keyboard) {
	ReleaseKeyboard();
    }
    if (seat.pointer) {
	ReleasePointer();
    }
    if (touch.touch) {
	ReleaseTouch();
    }
    CursorsTerminate();
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlSeatForgetWindow --
 *
 *	Called when a window is destroyed: the seat no longer sends events
 *	to it.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Clears each reference of the seat to the window, and stops the key
 *	repeat when the window had the keyboard focus.
 *
 *----------------------------------------------------------------------
 */

void
TkWlSeatForgetWindow(
    TkWlWindow *win)
{
    if (seat.keyboardWin == win) {
	StopRepeat();
	seat.keyboardWin = NULL;
    }
    if (seat.pointerWin == win) {
	seat.pointerWin = NULL;
    }
    if (seat.keyboardLeft == win) {
	seat.keyboardLeft = NULL;
    }
    if (seat.pointerLeft == win) {
	seat.pointerLeft = NULL;
    }
    if (touch.win == win) {
	touch.win = NULL;
    }

    /*
     * The input on the popups of the window has no window to go to.
     */
    {
	int i = 0;

	while (i < numPopupRefs) {
	    if (popupRefs[i].win == win) {
		popupRefs[i] = popupRefs[--numPopupRefs];
	    } else {
		i++;
	    }
	}
    }
}

/*
 *----------------------------------------------------------------------
 *
 * FlushLeave --
 *
 *	Gives the window that the pointer or the keyboard focus left its
 *	leave callback.  A leave waits until the end of the dispatch: an
 *	enter on a popup of the same window in that time cancels it.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Calls the leave callbacks of the window that the pointer left and of
 *	the window that lost the keyboard focus, and clears both.
 *
 *----------------------------------------------------------------------
 */

static void
FlushLeave(void)
{
    TkWlWindow *win = seat.pointerLeft;

    seat.pointerLeft = NULL;
    if (win && win->callbacks && win->callbacks->cursorEnter) {
	win->callbacks->cursorEnter(win, 0);
    }
    win = seat.keyboardLeft;
    seat.keyboardLeft = NULL;
    if (win && win->callbacks && win->callbacks->focus) {
	win->callbacks->focus(win, 0);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * ResolveSurface --
 *
 *	The window of a surface: the window itself, or the window that a
 *	popup belongs to.  *dxPtr and *dyPtr get the offset of the surface
 *	in the window.
 *
 * Results:
 *	The window, or NULL for a surface of no window.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

static TkWlWindow *
ResolveSurface(
    struct wl_surface *surface,
    int *dxPtr,
    int *dyPtr)
{
    int i;

    if (dxPtr) {
	*dxPtr = 0;
    }
    if (dyPtr) {
	*dyPtr = 0;
    }
    if (surface == NULL) {
	return NULL;
    }
    for (i = 0; i < numPopupRefs; i++) {
	if (popupRefs[i].surface == surface) {
	    if (dxPtr) {
		*dxPtr = popupRefs[i].x;
	    }
	    if (dyPtr) {
		*dyPtr = popupRefs[i].y;
	    }
	    return popupRefs[i].win;
	}
    }
    return TkWlWindowFromSurface(surface);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlAddPopupSurface, TkWlMovePopupSurface, TkWlRemovePopupSurface --
 *
 *	Record the surface of a popup, the window that it belongs to, and
 *	its place in that window, for the input on it.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Changes the table of the popup surfaces.  TkWlAddPopupSurface does
 *	nothing when the table is full.
 *
 *----------------------------------------------------------------------
 */

void
TkWlAddPopupSurface(
    struct wl_surface *surface,
    TkWlWindow *win,
    int x,
    int y)
{
    if (numPopupRefs >= TKWL_MAX_POPUPS) {
	return;
    }
    popupRefs[numPopupRefs].surface = surface;
    popupRefs[numPopupRefs].win = win;
    popupRefs[numPopupRefs].x = x;
    popupRefs[numPopupRefs].y = y;
    numPopupRefs++;
}

void
TkWlMovePopupSurface(
    struct wl_surface *surface,
    int x,
    int y)
{
    int i;

    for (i = 0; i < numPopupRefs; i++) {
	if (popupRefs[i].surface == surface) {
	    popupRefs[i].x = x;
	    popupRefs[i].y = y;
	}
    }
}

void
TkWlRemovePopupSurface(
    struct wl_surface *surface)
{
    int i;

    for (i = 0; i < numPopupRefs; i++) {
	if (popupRefs[i].surface == surface) {
	    popupRefs[i] = popupRefs[--numPopupRefs];
	    return;
	}
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlPopupGrabSerial --
 *
 *	The serial for the grab of a popup: the serial of the press of a
 *	button or a key that is still held.  0 when no button and no key is
 *	held, for example when a script posts a menu: then the popup takes
 *	no grab, because the compositor refuses a grab with no press.
 *
 * Results:
 *	The serial, or 0.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

uint32_t
TkWlPopupGrabSerial(void)
{
    if (seat.buttonsDown == 0 && seat.keysDown == 0) {
	return 0;
    }
    return seat.pressSerial;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlLastInputSerial, TkWlGetCursorPos --
 *
 *	The serial of the last key or button event, for requests that need
 *	one.  The last position of the pointer on a window.
 *
 * Results:
 *	The serial.  TkWlGetCursorPos gives the position in *xPtr and *yPtr.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

uint32_t
TkWlLastInputSerial(void)
{
    return seat.lastSerial;
}

void
TkWlGetCursorPos(
    TkWlWindow *win,
    double *xPtr,
    double *yPtr)
{
    if (xPtr) {
	*xPtr = win ? win->cursorX : 0.0;
    }
    if (yPtr) {
	*yPtr = win ? win->cursorY : 0.0;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * Cursors --
 *
 *	A standard cursor is a shape of wp_cursor_shape_device_v1, which
 *	the compositor draws from its own theme.  Without that protocol, Tk
 *	loads the cursor theme of the user with libwayland-cursor
 *	(XCURSOR_THEME, XCURSOR_SIZE) and draws the cursor on a surface of
 *	its own.  A cursor from an image is a wl_shm buffer on that surface.
 *
 *	The cursor of a window is set again at each enter of the pointer,
 *	with the serial of that enter, as wl_pointer requires.
 *
 *----------------------------------------------------------------------
 */

struct TkWlCursor {
    int shape;			/* TKWL_CURSOR_*, or 0 for an image. */
    struct wl_buffer *buffer;	/* The image of an image cursor. */
    int xhot, yhot;
};

static struct {
    struct wp_cursor_shape_device_v1 *shapeDevice;
    struct wl_surface *surface;	/* Surface of a theme or image cursor. */
    struct wl_cursor_theme *theme;
    int themeScale;
} cursors;

/*
 * Names of the standard cursors in a cursor theme: the CSS name first,
 * then the X11 name.
 */

static const struct {
    int shape;
    const char *names[2];
} themeNames[] = {
    {TKWL_CURSOR_ARROW,		{"default", "left_ptr"}},
    {TKWL_CURSOR_POINTER,	{"pointer", "hand2"}},
    {TKWL_CURSOR_CROSSHAIR,	{"crosshair", "cross"}},
    {TKWL_CURSOR_IBEAM,		{"text", "xterm"}},
    {TKWL_CURSOR_RESIZE_ALL,	{"move", "fleur"}},
    {TKWL_CURSOR_RESIZE_EW,	{"ew-resize", "sb_h_double_arrow"}},
    {TKWL_CURSOR_RESIZE_NS,	{"ns-resize", "sb_v_double_arrow"}},
    {TKWL_CURSOR_RESIZE_NESW,	{"nesw-resize", "fd_double_arrow"}},
    {TKWL_CURSOR_RESIZE_NWSE,	{"nwse-resize", "bd_double_arrow"}},
    {0,				{NULL, NULL}}
};

TkWlCursor *
TkWlCreateStandardCursor(
    int shape)
{
    TkWlCursor *cursor = (TkWlCursor *) Tcl_Alloc(sizeof(TkWlCursor));

    memset(cursor, 0, sizeof(TkWlCursor));
    cursor->shape = shape;
    return cursor;
}

/*
 *----------------------------------------------------------------------
 *
 * CreateShmFile --
 *
 *	An anonymous file of the given size for a wl_shm pool.
 *
 * Results:
 *	The file descriptor, or -1.
 *
 * Side effects:
 *	Makes an anonymous file of the given size.
 *
 *----------------------------------------------------------------------
 */

static int
CreateShmFile(
    size_t size)
{
    int fd = -1;

#ifdef MFD_CLOEXEC
    fd = memfd_create("tk-cursor", MFD_CLOEXEC);
#endif
    if (fd < 0) {
	char name[64];

	snprintf(name, sizeof(name), "/tk-cursor-%ld-%p", (long) getpid(),
		(void *) &name);
	fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (fd >= 0) {
	    shm_unlink(name);
	}
    }
    if (fd >= 0 && ftruncate(fd, (off_t) size) < 0) {
	close(fd);
	fd = -1;
    }
    return fd;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlCreateCursor --
 *
 *	A cursor from an RGBA image, with its hot spot.
 *
 * Results:
 *	The cursor, or NULL if the compositor has no wl_shm or the buffer
 *	cannot be created.
 *
 * Side effects:
 *	Makes a wl_shm pool and a buffer with the pixels of the image.
 *
 *----------------------------------------------------------------------
 */

TkWlCursor *
TkWlCreateCursor(
    const TkWlImage *image,
    int xhot,
    int yhot)
{
    size_t stride, size;
    unsigned char *data;
    const unsigned char *src;
    struct wl_shm_pool *pool;
    TkWlCursor *cursor;
    int fd, i;

    if (tkWl.shm == NULL || image->width <= 0 || image->height <= 0) {
	return NULL;
    }
    stride = (size_t) image->width * 4;
    size = stride * image->height;
    fd = CreateShmFile(size);
    if (fd < 0) {
	return NULL;
    }
    data = (unsigned char *) mmap(NULL, size, PROT_READ | PROT_WRITE,
	    MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
	close(fd);
	return NULL;
    }

    /*
     * WL_SHM_FORMAT_ARGB8888 is premultiplied, in the byte order of the
     * host: B, G, R, A in memory on a little-endian host.
     */

    src = image->pixels;
    for (i = 0; i < image->width * image->height; i++, src += 4) {
	uint32_t a = src[3];
	uint32_t pixel = (a << 24)
		| (((uint32_t) src[0] * a / 255) << 16)
		| (((uint32_t) src[1] * a / 255) << 8)
		| ((uint32_t) src[2] * a / 255);

	((uint32_t *) data)[i] = pixel;
    }
    munmap(data, size);

    pool = wl_shm_create_pool(tkWl.shm, fd, (int32_t) size);
    cursor = (TkWlCursor *) Tcl_Alloc(sizeof(TkWlCursor));
    memset(cursor, 0, sizeof(TkWlCursor));
    cursor->buffer = wl_shm_pool_create_buffer(pool, 0, image->width,
	    image->height, (int32_t) stride, WL_SHM_FORMAT_ARGB8888);
    cursor->xhot = xhot;
    cursor->yhot = yhot;
    wl_shm_pool_destroy(pool);
    close(fd);
    return cursor;
}

void
TkWlDestroyCursor(
    TkWlCursor *cursor)
{
    if (cursor == NULL) {
	return;
    }
    if (cursor->buffer) {
	wl_buffer_destroy(cursor->buffer);
    }
    Tcl_Free(cursor);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlSetCursor --
 *
 *	Sets the cursor of a window.  NULL is the default arrow.  The
 *	cursor shows at once if the pointer is on the window.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Changes the cursor of the window, and of the pointer when it is on
 *	the window.
 *
 *----------------------------------------------------------------------
 */

void
TkWlSetCursor(
    TkWlWindow *win,
    TkWlCursor *cursor)
{
    win->cursor = cursor;
    if (seat.pointerWin == win) {
	TkWlApplyCursor(win);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * SetSurfaceCursor --
 *
 *	Shows a buffer on the cursor surface as the cursor of the pointer.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Makes the cursor surface if it is not there, attaches the buffer,
 *	and sets the cursor of the pointer.
 *
 *----------------------------------------------------------------------
 */

static void
SetSurfaceCursor(
    struct wl_buffer *buffer,
    int scale,
    int xhot,
    int yhot)
{
    if (cursors.surface == NULL) {
	cursors.surface = wl_compositor_create_surface(tkWl.compositor);
    }
    wl_surface_attach(cursors.surface, buffer, 0, 0);
    if (wl_proxy_get_version((struct wl_proxy *) cursors.surface)
	    >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
	wl_surface_set_buffer_scale(cursors.surface, scale);
    }
    wl_surface_damage(cursors.surface, 0, 0, INT32_MAX, INT32_MAX);
    wl_surface_commit(cursors.surface);
    wl_pointer_set_cursor(seat.pointer, seat.enterSerial, cursors.surface,
	    xhot, yhot);
}

/*
 *----------------------------------------------------------------------
 *
 * SetThemeCursor --
 *
 *	Shows a standard cursor from the cursor theme of the user, at the
 *	scale of the window.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Loads the cursor theme again when the scale changes, and shows the
 *	cursor on the cursor surface.
 *
 *----------------------------------------------------------------------
 */

static void
SetThemeCursor(
    TkWlWindow *win,
    int shape)
{
    struct wl_cursor *wlCursor = NULL;
    struct wl_cursor_image *image;
    struct wl_buffer *buffer;
    int scale = win->scale120 > 0 ? (win->scale120 + 119) / 120
	    : win->bufferScale > 0 ? win->bufferScale : 1;
    int i, j;

    if (cursors.theme == NULL || cursors.themeScale != scale) {
	const char *sizeStr = getenv("XCURSOR_SIZE");
	int size = sizeStr ? atoi(sizeStr) : 0;

	if (size <= 0) {
	    size = 24;
	}
	if (cursors.theme) {
	    wl_cursor_theme_destroy(cursors.theme);
	}
	cursors.theme = wl_cursor_theme_load(getenv("XCURSOR_THEME"),
		size * scale, tkWl.shm);
	cursors.themeScale = scale;
	if (cursors.theme == NULL) {
	    return;
	}
    }
    for (i = 0; themeNames[i].shape; i++) {
	if (themeNames[i].shape == shape) {
	    for (j = 0; j < 2 && wlCursor == NULL; j++) {
		wlCursor = wl_cursor_theme_get_cursor(cursors.theme,
			themeNames[i].names[j]);
	    }
	    break;
	}
    }
    if (wlCursor == NULL) {
	wlCursor = wl_cursor_theme_get_cursor(cursors.theme, "left_ptr");
    }
    if (wlCursor == NULL || wlCursor->image_count < 1) {
	return;
    }
    image = wlCursor->images[0];
    buffer = wl_cursor_image_get_buffer(image);
    if (buffer) {
	SetSurfaceCursor(buffer, scale, (int) image->hotspot_x / scale,
		(int) image->hotspot_y / scale);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlApplyCursor --
 *
 *	Shows the cursor of a window, which has the pointer.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets the cursor of the pointer: the image of the window, a shape of
 *	wp_cursor_shape_v1, or a cursor of the theme.
 *
 *----------------------------------------------------------------------
 */

void
TkWlApplyCursor(
    TkWlWindow *win)
{
    TkWlCursor *cursor = win->cursor;
    int shape;

    if (seat.pointer == NULL) {
	return;
    }
    if (cursor && cursor->buffer) {
	SetSurfaceCursor(cursor->buffer, 1, cursor->xhot, cursor->yhot);
	return;
    }
    shape = cursor ? cursor->shape : TKWL_CURSOR_ARROW;
    if (tkWl.cursorShapeManager) {
	if (cursors.shapeDevice == NULL) {
	    cursors.shapeDevice = wp_cursor_shape_manager_v1_get_pointer(
		    tkWl.cursorShapeManager, seat.pointer);
	}
	wp_cursor_shape_device_v1_set_shape(cursors.shapeDevice,
		seat.enterSerial, (uint32_t) shape);
    } else if (tkWl.shm) {
	SetThemeCursor(win, shape);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlCursorsReleasePointer, TkWlCursorsTerminate --
 *
 *	Free the objects of the cursors that belong to the pointer, and the
 *	others at the end.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Destroys the objects of the cursors.
 *
 *----------------------------------------------------------------------
 */

void
TkWlCursorsReleasePointer(void)
{
    if (cursors.shapeDevice) {
	wp_cursor_shape_device_v1_destroy(cursors.shapeDevice);
	cursors.shapeDevice = NULL;
    }
}

static void
CursorsTerminate(void)
{
    TkWlCursorsReleasePointer();
    if (cursors.surface) {
	wl_surface_destroy(cursors.surface);
	cursors.surface = NULL;
    }
    if (cursors.theme) {
	wl_cursor_theme_destroy(cursors.theme);
	cursors.theme = NULL;
    }
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
