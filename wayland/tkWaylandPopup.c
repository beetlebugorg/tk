/*
 * tkWaylandPopup.c --
 *
 *	Native Wayland popups for Tk using wl_shm.
 *
 *	A popup is a wl_surface with wl_shm buffers. It uses a software
 *	renderer that renders to the SHM buffer using NanoVG's GLES3 backend.
 *
 *	Menus and override-redirect toplevels are xdg_popups: the compositor
 *	places them with an xdg_positioner, relative to an anchor rectangle
 *	in the parent, and flips or slides them so that they stay on the
 *	output.  So they can leave the window that posted them.  A menu that
 *	the user posts with a press takes a grab: the compositor gives it the
 *	input and sends popup_done when the user clicks outside it.  The xdg
 *	objects of the popups use a queue of their own (tkWl.popupQueue), so
 *	that a new popup can wait for its first configure without a dispatch
 *	of the input of the windows.  The input on a popup goes to the
 *	window that posted it, in the coordinates of that window
 *	(TkWlAddPopupSurface).
 *
 *	A popup on a window that is not mapped, and the menubar, which is a
 *	part of its window, are wl_subsurfaces of the window.
 *
 * Copyright © 2026 Kevin Walzer
 * Copyright © 2026 Marc Culler
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a FOR DISCLAIMER OF ALL WARRANTIES.
 */

/* Debugging
#define DEBUG_CHANNEL stdout
#define DEBUG_LABEL popup
*/

#include <tcl.h>
#include "tkInt.h"
#include "tkWaylandInt.h"
#include <wayland-client.h>
#include <wayland-util.h>
#include "xdg-shell-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "tkWaylandDisplay.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <math.h>

/*
 * Forward declarations from tkWaylandFont.c.
 */
MODULE_SCOPE int TkWaylandLoadNamedFontIntoContext(TkWlRenderer *vg, const char *tkFontName);
MODULE_SCOPE void TkWaylandFontContextDestroyed(TkWlRenderer *vg);

/*
 * Software renderer context - uses NanoVG with a custom renderer that outputs
 * to a memory buffer.
 */
typedef struct SoftRenderer {
    TkWlRenderer *vg;         /* The renderer of the popup. */
    unsigned char *pixels;    /* Raw pixel data in RGBA format. */
    int width;
    int height;
    int stride;
    int size;
    int needs_redraw;
    TkWlTarget *target;       /* Offscreen target sized to width x height. */
} SoftRenderer;

/*
 * wl_shm buffer structure.
 */
typedef struct WlShmBuffer {
    struct wl_buffer *buffer;
    void *data;
    int width;
    int height;
    int stride;
    int size;
    int in_use;
    struct wl_list link;
} WlShmBuffer;

/*
 * Internal popup structure (opaque in tkWaylandInt.h).
 */
struct TkWaylandPopup {
    /* Wayland objects. */
    struct wl_surface     *surface;
    struct wl_subsurface  *subsurface;
    struct wl_region      *inputRegion;
    struct wl_surface     *parentSurface;

    /* Geometry. */
    int                    width;
    int                    height;
    int                    x, y;

    /*
     * The scale of the parent window.  The buffer has bw x bh pixels,
     * and the viewport (or the buffer scale) shows it at width x height.
     */
    float                  scale;
    int                    bw, bh;
    struct wp_viewport    *viewport;

    /*
     * The room for the shadow on each side, in logical pixels.  The
     * surface has the size plus this room on each side, and the window
     * geometry of the xdg_surface is the part inside.  0 for a popup
     * with no shadow, or a popup that is not an xdg_popup.
     */
    int                    margin;
    int                    darkFrame;

    /* State. */
    int                    drawing;
    TkWlWindow            *parentWin;
    int                    isSubsurface;  /* Always 1 for subsurface popups. */
    int                    surfaceMapped;

    /* Software renderer. */
    SoftRenderer          *renderer;

    /* wl_shm buffers. */
    struct wl_shm         *shm;
    WlShmBuffer           *current_buffer;
    WlShmBuffer           *pending_buffer;
    struct wl_list        buffers;
    int                    buffer_count;

    /* Border configuration. */
    int                    drawBorder;
    unsigned char          borderR, borderG, borderB, borderA;
    int                    drawShadow;

    /*
     * xdg_popup.  x and y above are the place in the parent window that
     * the last configure gave.
     */
    struct xdg_surface    *xdgSurface;
    struct xdg_popup      *xdgPopup;
    TkWaylandPopup        *parentPopup;  /* Parent popup, or NULL when the
					  * parent is the window. */
    int                    place;        /* TKWAYLAND_POPUP_*. */
    int                    anchorX, anchorY, anchorW, anchorH;
					 /* Anchor rectangle in the window. */
    uint32_t               grabSerial;   /* 0 for no grab. */
    int                    configured;   /* 1 after the first configure. */
    int                    dismissed;    /* 1 after popup_done. */
    int                    shown;        /* 1 after the frame of the first
					  * buffer of the xdg role. */
    struct wl_callback    *shownCallback;
    void                 (*doneProc)(void *clientData);
    void                  *doneData;
    TkWaylandPopup        *nextPtr;      /* Next in popupList. */
};


/* Global state for this module. */
static struct {
    struct wl_compositor *compositor;
    struct wl_subcompositor *subcompositor;
    struct wl_shm        *shm;
    struct wl_display    *wlDisplay;
    TkWlWindow           *mainWindow;
    int                   initialized;
} popupGlobals = {
    .compositor = NULL,
    .subcompositor = NULL,
    .shm = NULL,
    .wlDisplay = NULL,
    .mainWindow = NULL,
    .initialized = 0
};

/*
 * The look of a popup with a shadow (a menu): the room for the shadow on
 * each side, the radius of the corners, and the number of layers of the
 * shadow, each one half a pixel larger than the one inside it.
 */
#define TKWL_POPUP_SHADOW	12
#define TKWL_POPUP_RADIUS	8
#define TKWL_SHADOW_LAYERS	16
#define TKWL_SHADOW_ALPHA	0.0123f
#define TKWL_SHADOW_DROP	2

/*
 * All the popups that exist, so that the xdg roles of the children of a
 * popup go first (xdg-shell destroys popups from the topmost down), and
 * so that the shutdown releases the objects of the compositor.
 */

static TkWaylandPopup *popupList = NULL;

static void		UnlinkAndFree(TkWaylandPopup *popup);


/*
 *----------------------------------------------------------------------
 * PopupSetSize, PopupMakeViewport, PopupApplyScale --
 *
 *     A popup draws at the scale of its parent window, as the window
 *     does, so that its text is as sharp.  With wp_viewporter the buffer
 *     has the device pixels of the size and a viewport gives the size in
 *     the surface.  Without it, the buffer scale is the scale rounded up
 *     to an integer.
 *----------------------------------------------------------------------
 */

static void
PopupSetSize(
    TkWaylandPopup *popup,
    int width,
    int height)
{
    float scale = 1.0f;

    popup->width = width;
    popup->height = height;
    if (popup->parentWin) {
	TkWlGetWindowContentScale(popup->parentWin, &scale, NULL);
    }
    if (!(scale >= 1.0f)) {
	scale = 1.0f;
    }
    if (tkWl.viewporter == NULL) {
	scale = ceilf(scale);
    }
    popup->scale = scale;
    popup->bw = (int) ceilf((width + 2 * popup->margin) * scale);
    popup->bh = (int) ceilf((height + 2 * popup->margin) * scale);
    if (popup->bw < 1) {
	popup->bw = 1;
    }
    if (popup->bh < 1) {
	popup->bh = 1;
    }

    /*
     * A buffer of 16384 x 16384 pixels has 1 GiB: the shm sizes stay
     * inside an int.
     */
    if (popup->bw > 16384) {
	popup->bw = 16384;
    }
    if (popup->bh > 16384) {
	popup->bh = 16384;
    }
}

static void
PopupMakeViewport(
    TkWaylandPopup *popup)
{
    if (popup->surface && tkWl.viewporter && popup->viewport == NULL) {
	popup->viewport = wp_viewporter_get_viewport(tkWl.viewporter,
		popup->surface);
    }
}

/*
 * PopupSetShape --
 *
 *     For a popup with a shadow: the window geometry is the part inside
 *     the room of the shadow, so that the compositor places that part,
 *     and the input region is the same part, so that a press on the
 *     shadow is outside the popup.
 */

static void
PopupSetShape(
    TkWaylandPopup *popup)
{
    struct wl_region *region;

    if (popup->margin <= 0 || popup->xdgSurface == NULL) {
	return;
    }
    xdg_surface_set_window_geometry(popup->xdgSurface, popup->margin,
	    popup->margin, popup->width, popup->height);
    region = wl_compositor_create_region(popupGlobals.compositor);
    if (region) {
	wl_region_add(region, popup->margin, popup->margin, popup->width,
		popup->height);
	wl_surface_set_input_region(popup->surface, region);
	wl_region_destroy(region);
    }
}

static void
PopupApplyScale(
    TkWaylandPopup *popup)
{
    if (popup->viewport) {
	wp_viewport_set_destination(popup->viewport,
		popup->width + 2 * popup->margin,
		popup->height + 2 * popup->margin);
    } else if (popup->surface) {
	wl_surface_set_buffer_scale(popup->surface, (int) popup->scale);
    }
}

/*
 * Forward declarations for static functions.
 */

static struct wl_surface *TkWaylandPopupGetWLSurface(TkWlWindow *window);
static int TkWaylandPopupBindGlobals(void);
static int MakeXdgRole(TkWaylandPopup *popup);
static void DestroyXdgRole(TkWaylandPopup *popup);
static void RemapXdgRole(TkWaylandPopup *popup);
static void PopupWatchShown(TkWaylandPopup *popup);
static SoftRenderer* TkWaylandPopupCreateRenderer(int width, int height);
static void TkWaylandPopupDestroyRenderer(SoftRenderer *renderer);
static void TkWaylandPopupRendererClear(SoftRenderer *renderer,
    unsigned char r, unsigned char g, unsigned char b, unsigned char a);
static WlShmBuffer* TkWaylandPopupCreateShmBuffer(struct wl_shm *shm, int width, int height);
static void TkWaylandPopupDestroyShmBuffer(WlShmBuffer *buffer);
static void TkWaylandPopupReleaseBuffer(void *data, struct wl_buffer *buffer);
static int TkWaylandPopupAttachBuffer(TkWaylandPopup *popup, WlShmBuffer *buffer);
static void TkWaylandPopupCopyPixelsToBuffer(TkWaylandPopup *popup, WlShmBuffer *buffer);
static void TkWaylandPopupPruneBuffers(TkWaylandPopup *popup, WlShmBuffer *keep);
static void TkWaylandPopupFlushPixels(TkWaylandPopup *popup);

/* wl_buffer listener for release events. */
static const struct wl_buffer_listener buffer_listener = {
    .release = TkWaylandPopupReleaseBuffer
};

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupCreateRenderer --
 *
 *     Create a software renderer with NanoVG context for drawing.
 *     Loads fonts directly into the context - fonts are context-local.
 *
 * Results:
 *     Pointer to SoftRenderer or NULL on failure.
 *
 * Side effects:
 *     Allocates memory for pixel buffer and creates NanoVG context.
 *----------------------------------------------------------------------
 */

static SoftRenderer*
TkWaylandPopupCreateRenderer(
    int width,
    int height)
{
    SoftRenderer *renderer;
    int stride = width * 4;  /* RGBA. */
    int size = stride * height;

    DEBUG_LOG("TkWaylandPopupCreateRenderer: creating renderer %dx%d", width, height);

    renderer = (SoftRenderer *)calloc(1, sizeof(SoftRenderer));
    if (!renderer) {
        DEBUG_LOG("TkWaylandPopupCreateRenderer: malloc failed");
        return NULL;
    }

    renderer->pixels = (unsigned char *)malloc(size);
    if (!renderer->pixels) {
        DEBUG_LOG("TkWaylandPopupCreateRenderer: pixel buffer malloc failed");
        free(renderer);
        return NULL;
    }

    renderer->width = width;
    renderer->height = height;
    renderer->stride = stride;
    renderer->size = size;
    renderer->needs_redraw = 1;
    renderer->target = NULL;

    /* Clear the buffer to transparent. */
    memset(renderer->pixels, 0, size);

    /*
     * Create a renderer with the context of the main window, and a
     * dedicated offscreen target sized exactly to this popup.
     */
    if (!popupGlobals.mainWindow) {
        DEBUG_LOG("TkWaylandPopupCreateRenderer: WARNING - no main window, "
                  "GL context may not be current");
    }
    renderer->vg = TkWlCreateRenderer(popupGlobals.mainWindow,
            TKWL_STENCIL_STROKES | TKWL_DEBUG);
    if (renderer->vg) {
        renderer->target = TkWlRCreateTarget(renderer->vg, width, height);
    }
    if (!renderer->target) {
        DEBUG_LOG("TkWaylandPopupCreateRenderer: no target");
        if (renderer->vg) {
            TkWlDeleteRenderer(renderer->vg);
        }
        free(renderer->pixels);
        free(renderer);
        return NULL;
    }
    DEBUG_LOG("TkWaylandPopupCreateRenderer: renderer %p created", (void*)renderer->vg);
    /*
     * Load fonts using the Tk font system.
     * The fonts will be loaded on demand. Guard: during very early
     * startup Tk_MainWindow may not yet be mapped, so TkWaylandGetTkWindow
     * can return NULL and InitFont would have dereferenced NULL -> segv.
     * InitFont now handles NULL, but we also tolerate failure here.
     */
    {
        int fid;
        fid = TkWaylandLoadNamedFontIntoContext(renderer->vg, "sans");
        if (fid < 0) DEBUG_LOG("PopupCreateRenderer: sans load failed (expected if fonts missing)");
        fid = TkWaylandLoadNamedFontIntoContext(renderer->vg, "TkDefaultFont");
        fid = TkWaylandLoadNamedFontIntoContext(renderer->vg, "TkMenuFont");
        (void) fid;
    }
    DEBUG_LOG("TkWaylandPopupCreateRenderer: fonts registered using Tk font system");
    /* Initialize the target's contents to actual transparent. */
    TkWlRClearTarget(renderer->vg, renderer->target, TkWlRGBA(0, 0, 0, 0));
    DEBUG_LOG("TkWaylandPopupCreateRenderer: renderer %p created", (void*)renderer);

    return renderer;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupDestroyRenderer --
 *
 *     Destroy a software renderer and free its resources.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Frees pixel buffer and NanoVG context.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupDestroyRenderer(
    SoftRenderer *renderer)
{
    if (!renderer) return;

    DEBUG_LOG("TkWaylandPopupDestroyRenderer: destroying renderer %p", (void*)renderer);

    if (renderer->vg) {
        /*
         * Must happen before TkWlDeleteRenderer(): once the renderer is
         * freed, its address may be reused by the very next popup's
         * TkWlCreateRenderer() call, and any stale EnsureNvgFont() cache
         * entries still pointing at this address would then be
         * mistaken for entries belonging to the new context.
         */
        TkWaylandFontContextDestroyed(renderer->vg);
        if (renderer->target) {
            TkWlRDeleteTarget(renderer->vg, renderer->target);
            renderer->target = NULL;
        }
	GL_DEBUG_LOG("TkWaylandPopupDestroyRenderer: before\n");
        TkWlDeleteRenderer(renderer->vg);
	GL_DEBUG_LOG("TkWaylandPopupDestroyRenderer: after\n");
        renderer->vg = NULL;
    }

    if (renderer->pixels) {
        free(renderer->pixels);
        renderer->pixels = NULL;
    }

    free(renderer);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupRendererClear --
 *
 *     Clear the renderer's pixel buffer to a solid color.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Fills the entire pixel buffer with the specified color.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupRendererClear(
    SoftRenderer *renderer,
    unsigned char r,
    unsigned char g,
    unsigned char b,
    unsigned char a)
{
    if (!renderer || !renderer->pixels) return;

    /* WL_SHM_FORMAT_ARGB8888 packs, from MSB to LSB, as A,R,G,B. */
    unsigned int color = (a << 24) | (r << 16) | (g << 8) | b;
    unsigned int *pixels = (unsigned int *)renderer->pixels;
    int count = renderer->size / 4;

    for (int i = 0; i < count; i++) {
        pixels[i] = color;
    }

    renderer->needs_redraw = 1;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupCopyPixelsToBuffer --
 *
 *     Copy the renderer's pixel data to a SHM buffer.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Copies pixel data to the buffer.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupCopyPixelsToBuffer(
    TkWaylandPopup *popup,
    WlShmBuffer *buffer)
{
    if (!popup || !popup->renderer || !popup->renderer->pixels || !buffer || !buffer->data) {
        return;
    }

    int copy_size = popup->renderer->size;
    if (copy_size > buffer->size) {
        copy_size = buffer->size;
    }

    /*
     * renderer->pixels comes from TkWlRReadTarget (RGBA), so
     * each pixel is stored in memory as R,G,B,A. wl_shm's ARGB8888
     * format (the only alpha format every compositor is guaranteed to
     * support) is defined MSB-to-LSB as A,R,G,B, which in little-endian
     * memory bytes is B,G,R,A. A straight memcpy leaves red and blue
     * swapped on screen, so swap them per pixel on the way in instead.
     */
    int pixelCount = copy_size / 4;
    const unsigned char *src = popup->renderer->pixels;
    unsigned char *dst = (unsigned char *)buffer->data;
    for (int i = 0; i < pixelCount; i++) {
        dst[0] = src[2];  /* B. */
        dst[1] = src[1];  /* G. */
        dst[2] = src[0];  /* R. */
        dst[3] = src[3];  /* A. */
        src += 4;
        dst += 4;
    }

    DEBUG_LOG("TkWaylandPopupCopyPixelsToBuffer: copied %d bytes (R/B swapped for ARGB8888)", copy_size);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupReleaseBuffer --
 *
 *     Callback when the compositor releases a buffer.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Marks the buffer as available for reuse.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupReleaseBuffer(
    void *data,
    struct wl_buffer *buffer)
{
    WlShmBuffer *buf = (WlShmBuffer *)data;
    if (buf) {
        buf->in_use = 0;
        DEBUG_LOG("TkWaylandPopupReleaseBuffer: released buffer %p", (void*)buf);
    }
    (void)buffer;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupCreateShmBuffer --
 *
 *     Create a wl_shm buffer for the given dimensions.
 *
 * Results:
 *     Pointer to WlShmBuffer or NULL on failure.
 *
 * Side effects:
 *     Allocates shared memory and creates a wl_buffer.
 *----------------------------------------------------------------------
 */

static WlShmBuffer*
TkWaylandPopupCreateShmBuffer(
    struct wl_shm *shm,
    int width,
    int height)
{
    WlShmBuffer *buffer;
    int fd;
    int stride = width * 4;  /* RGBA. */
    int size = stride * height;
    void *data;
    struct wl_shm_pool *pool;

    if (!shm || width <= 0 || height <= 0) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: invalid parameters");
        return NULL;
    }

    /* Create a temporary file for shared memory. */
    char filename[512];
    const char *runtimeDir = getenv("XDG_RUNTIME_DIR");

    snprintf(filename, sizeof(filename), "%s/wl-popup-shm-XXXXXX",
             (runtimeDir && *runtimeDir) ? runtimeDir : "/tmp");
    fd = mkstemp(filename);
    if (fd < 0) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: mkstemp failed: %s", strerror(errno));
        return NULL;
    }

    /* Unlink the file immediately. */
    unlink(filename);

    /* Set the size of the file. */
    if (ftruncate(fd, size) < 0) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: ftruncate failed: %s", strerror(errno));
        close(fd);
        return NULL;
    }

    /* Map the file into memory. */
    data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: mmap failed: %s", strerror(errno));
        close(fd);
        return NULL;
    }

    /* Create a wl_shm_pool. */
    pool = wl_shm_create_pool(shm, fd, size);
    if (!pool) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: wl_shm_create_pool failed");
        munmap(data, size);
        close(fd);
        return NULL;
    }

    /* Create the wl_buffer. */
    struct wl_buffer *wl_buf = wl_shm_pool_create_buffer(
        pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);

    wl_shm_pool_destroy(pool);
    close(fd);

    if (!wl_buf) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: wl_shm_pool_create_buffer failed");
        munmap(data, size);
        return NULL;
    }

    /* Allocate and initialize the buffer structure. */
    buffer = (WlShmBuffer *)calloc(1, sizeof(WlShmBuffer));
    if (!buffer) {
        DEBUG_LOG("TkWaylandPopupCreateShmBuffer: malloc failed");
        wl_buffer_destroy(wl_buf);
        munmap(data, size);
        return NULL;
    }

    buffer->buffer = wl_buf;
    buffer->data = data;
    buffer->width = width;
    buffer->height = height;
    buffer->stride = stride;
    buffer->size = size;
    buffer->in_use = 0;

    /* Add buffer listener. */
    wl_buffer_add_listener(wl_buf, &buffer_listener, buffer);

    DEBUG_LOG("TkWaylandPopupCreateShmBuffer: created buffer %p size %dx%d",
              (void*)buffer, width, height);

    return buffer;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupDestroyShmBuffer --
 *
 *     Destroy a wl_shm buffer and free its resources.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Frees shared memory and destroys wl_buffer.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupDestroyShmBuffer(
    WlShmBuffer *buffer)
{
    struct wl_buffer *wlBuffer;
    void *data;
    size_t size;

    if (buffer == NULL) {
        return;
    }

    DEBUG_LOG("TkWaylandPopupDestroyShmBuffer: destroying buffer %p",
              (void *)buffer);

    /*
     * Save state and clear pointers first to reduce the chance of
     * accidental double-destruction.
     */
    wlBuffer = buffer->buffer;
    data = buffer->data;
    size = buffer->size;

    buffer->buffer = NULL;
    buffer->data = NULL;
    buffer->size = 0;

    /*
     * Don't send Wayland protocol requests once shutdown has begun.
     */
    if (!shutdownInProgress && wlBuffer != NULL) {
        wl_buffer_destroy(wlBuffer);
    }

    /*
     * These are client-side resources and should always be released.
     */
    if (data != NULL) {
        munmap(data, size);
    }

    free(buffer);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupAttachBuffer --
 *
 *     Attach a wl_shm buffer to the popup surface and commit it.
 *
 * Results:
 *     1 on success, 0 on failure.
 *
 * Side effects:
 *     Attaches buffer to surface and marks it as in use.
 *----------------------------------------------------------------------
 */

static int
TkWaylandPopupAttachBuffer(
    TkWaylandPopup *popup,
    WlShmBuffer *buffer)
{
    if (!popup || !popup->surface || !buffer || !buffer->buffer) {
        DEBUG_LOG("TkWaylandPopupAttachBuffer: invalid parameters");
        return 0;
    }

    if (popup->xdgSurface && !popup->configured) {
	/* A buffer before the first configure is a protocol error. */
	return 0;
    }

    /* Attach the buffer to the surface. */
    PopupApplyScale(popup);
    PopupWatchShown(popup);
    wl_surface_attach(popup->surface, buffer->buffer, 0, 0);
    wl_surface_damage(popup->surface, 0, 0, popup->width + 2 * popup->margin,
	    popup->height + 2 * popup->margin);
    wl_surface_commit(popup->surface);

    buffer->in_use = 1;
    popup->current_buffer = buffer;

    DEBUG_LOG("TkWaylandPopupAttachBuffer: attached buffer %p to surface %p",
              (void*)buffer, (void*)popup->surface);

    return 1;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupGetWLSurface --
 *
 *     Get the wl_surface associated with a Wayland window.
 *
 * Results:
 *     struct wl_surface* or NULL.
 *
 * Side effects:
 *     None.
 *----------------------------------------------------------------------
 */

static struct wl_surface *
TkWaylandPopupGetWLSurface(
    TkWlWindow *window)
{
    if (!window) return NULL;
    return TkWlGetSurface(window);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupBindGlobals --
 *
 *     Bind the global Wayland objects from the main module or from
 *     the Wayland registry.
 *
 * Results:
 *     1 on success, 0 on failure.
 *
 * Side effects:
 *     Sets up popupGlobals with the shared objects.
 *----------------------------------------------------------------------
 */

static int
TkWaylandPopupBindGlobals(void)
{
    DEBUG_LOG("TkWaylandPopupBindGlobals: binding globals");

    /* The globals that tkWaylandDisplay.c bound. */
    popupGlobals.wlDisplay = tkWl.display;
    popupGlobals.compositor = tkWl.compositor;
    popupGlobals.subcompositor = tkWl.subcompositor;
    popupGlobals.shm = tkWl.shm;
    if (popupGlobals.wlDisplay && popupGlobals.compositor &&
        popupGlobals.subcompositor && popupGlobals.shm) {
        DEBUG_LOG("All globals bound successfully");
        return 1;
    }

    DEBUG_LOG("TkWaylandPopupBindGlobals: failed to bind all globals");
    return 0;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupInit --
 *
 *     Initialize the popup module with global Wayland objects.
 *
 * Results:
 *     1 on success, 0 on failure.
 *
 * Side effects:
 *     Stores Wayland global objects.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int TkWaylandPopupInit(void) {
    if (popupGlobals.initialized) {
        return 1;
    }

    DEBUG_LOG("Initializing Wayland SHM popup module");

    if (TkWaylandPopupBindGlobals()) {
        popupGlobals.initialized = 1;
        return 1;
    }

    return 1;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupSetMainWindow --
 *
 *     Set the main Wayland window for context sharing.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Stores the main window.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupSetMainWindow(
    TkWlWindow *window)
{
    if (!window) {
        DEBUG_LOG("TkWaylandPopupSetMainWindow: NULL window");
        return;
    }

    popupGlobals.mainWindow = window;
    DEBUG_LOG("TkWaylandPopupSetMainWindow: main window set");
}

/*
 *----------------------------------------------------------------------
 * TkWaylandSubsurfaceCreate --
 *
 *     Create a wl_subsurface using wl_shm buffers.
 *
 * Results:
 *     Pointer to TkWaylandPopup, or NULL on failure.
 *
 * Side effects:
 *     Creates Wayland objects and wl_shm buffers for the subsurface.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWaylandPopup *
TkWaylandSubsurfaceCreate(
    TkWlWindow *parentWin,
    int x,
    int y,
    int width,
    int height)
{
    TkWaylandPopup *popup;
    struct wl_surface *parentSurface;
    struct wl_display *display;

    DEBUG_LOG("TkWaylandSubsurfaceCreate: creating subsurface at (%d,%d) size %dx%d",
              x, y, width, height);

    if (!popupGlobals.initialized || !popupGlobals.compositor ||
        !popupGlobals.subcompositor || !popupGlobals.shm) {
        if (TkWaylandPopupBindGlobals()) {
            popupGlobals.initialized = 1;
        } else {
            DEBUG_LOG("TkWaylandSubsurfaceCreate: popup module not initialized");
            return NULL;
        }
    }

    if (!parentWin) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: no parent window");
        return NULL;
    }

    parentSurface = TkWaylandPopupGetWLSurface(parentWin);
    if (!parentSurface) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: no parent surface");
        return NULL;
    }

    display = popupGlobals.wlDisplay;
    if (!display) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: no Wayland display");
        return NULL;
    }

    popup = (TkWaylandPopup *)calloc(1, sizeof(TkWaylandPopup));
    if (!popup) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: malloc failed");
        return NULL;
    }
    popup->nextPtr = popupList;
    popupList = popup;

    popup->parentWin = parentWin;
    popup->parentSurface = parentSurface;
    PopupSetSize(popup, width, height);
    popup->x = x;
    popup->y = y;
    popup->isSubsurface = 1;
    popup->surfaceMapped = 1;
    popup->drawing = 0;
    popup->current_buffer = NULL;
    popup->pending_buffer = NULL;
    popup->shm = popupGlobals.shm;
    wl_list_init(&popup->buffers);
    popup->buffer_count = 0;

    /* Initialize border settings - default to enabled with visible gray. */
    popup->drawBorder = 1;
    popup->borderR = 180;  /* Visible gray. */
    popup->borderG = 180;
    popup->borderB = 180;
    popup->borderA = 255;
    popup->drawShadow = 1;

    /* Create the software renderer. */
    popup->renderer = TkWaylandPopupCreateRenderer(popup->bw, popup->bh);
    if (!popup->renderer) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: failed to create renderer");
        UnlinkAndFree(popup);
        return NULL;
    }

    /* Clear the renderer to transparent. */
    TkWaylandPopupRendererClear(popup->renderer, 0, 0, 0, 0);

    /* Create wl_surface. */
    popup->surface = wl_compositor_create_surface(popupGlobals.compositor);
    if (!popup->surface) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: failed to create wl_surface");
        TkWaylandPopupDestroyRenderer(popup->renderer);
        UnlinkAndFree(popup);
        return NULL;
    }
    PopupMakeViewport(popup);

    /* Create wl_subsurface. */
    popup->subsurface = wl_subcompositor_get_subsurface(
        popupGlobals.subcompositor, popup->surface, parentSurface);
    if (!popup->subsurface) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: failed to create subsurface");
        if (popup->viewport) {
            wp_viewport_destroy(popup->viewport);
        }
        wl_surface_destroy(popup->surface);
        TkWaylandPopupDestroyRenderer(popup->renderer);
        UnlinkAndFree(popup);
        return NULL;
    }

    wl_subsurface_set_position(popup->subsurface, x, y);
    wl_subsurface_set_sync(popup->subsurface);

    /* Ensure proper stacking. */
    if (popup->subsurface) {
        wl_subsurface_place_above(popup->subsurface, parentSurface);
        wl_surface_commit(parentSurface);
    }

    /* Create SHM buffer. */
    WlShmBuffer *buffer = TkWaylandPopupCreateShmBuffer(
        popupGlobals.shm, popup->bw, popup->bh);
    if (!buffer) {
        DEBUG_LOG("TkWaylandSubsurfaceCreate: failed to create SHM buffer");
        wl_subsurface_destroy(popup->subsurface);
        if (popup->viewport) {
            wp_viewport_destroy(popup->viewport);
        }
        wl_surface_destroy(popup->surface);
        TkWaylandPopupDestroyRenderer(popup->renderer);
        UnlinkAndFree(popup);
        return NULL;
    }

    wl_list_insert(&popup->buffers, &buffer->link);
    popup->buffer_count = 1;
    popup->current_buffer = buffer;

    /* Copy renderer pixels to buffer. */
    TkWaylandPopupCopyPixelsToBuffer(popup, buffer);

    /* Attach the buffer. */
    TkWaylandPopupAttachBuffer(popup, buffer);

    /* Set input region (empty = no input). */
    popup->inputRegion = wl_compositor_create_region(popupGlobals.compositor);
    if (popup->inputRegion) {
        wl_surface_set_input_region(popup->surface, popup->inputRegion);
        wl_region_destroy(popup->inputRegion);
        popup->inputRegion = NULL;
    }

    /* Commit parent surface. */
    wl_surface_commit(parentSurface);

    DEBUG_LOG("TkWaylandSubsurfaceCreate: subsurface created successfully");

    return popup;
}

/*
 *----------------------------------------------------------------------
 * The xdg_popup role --
 *
 *     XdgSurfaceConfigure acknowledges a configure.  XdgPopupConfigure
 *     records the place that the compositor chose, relative to the
 *     parent, and XdgPopupDone records that the compositor closed the
 *     popup, for example after a click outside a popup with a grab.
 *----------------------------------------------------------------------
 */

static void
XdgSurfaceConfigure(
    void *data,
    struct xdg_surface *xdgSurface,
    uint32_t serial)
{
    TkWaylandPopup *popup = (TkWaylandPopup *) data;

    xdg_surface_ack_configure(xdgSurface, serial);
    popup->configured = 1;
}

static const struct xdg_surface_listener xdgSurfaceListener = {
    .configure = XdgSurfaceConfigure
};

static void
XdgPopupConfigure(
    void *data,
    TCL_UNUSED(struct xdg_popup *),
    int32_t x,
    int32_t y,
    TCL_UNUSED(int32_t),	/* width */
    TCL_UNUSED(int32_t))	/* height */
{
    TkWaylandPopup *popup = (TkWaylandPopup *) data;

    popup->x = x + (popup->parentPopup ? popup->parentPopup->x : 0);
    popup->y = y + (popup->parentPopup ? popup->parentPopup->y : 0);
    TkWlMovePopupSurface(popup->surface, popup->x - popup->margin,
	    popup->y - popup->margin);
    DEBUG_LOG("XdgPopupConfigure: %p at (%d,%d)", (void *) popup,
	    popup->x, popup->y);
}

static void
XdgPopupDone(
    void *data,
    TCL_UNUSED(struct xdg_popup *))
{
    TkWaylandPopup *popup = (TkWaylandPopup *) data;

    popup->dismissed = 1;
    if (popup->doneProc) {
	popup->doneProc(popup->doneData);
    }
}

static const struct xdg_popup_listener xdgPopupListener = {
    .configure = XdgPopupConfigure,
    .popup_done = XdgPopupDone
};

/*
 *----------------------------------------------------------------------
 * MakeXdgRole --
 *
 *     Gives the surface of a popup the role of an xdg_popup, with a
 *     positioner from its anchor, and waits for the first configure.
 *
 *     The anchor rectangle is in the coordinates of the window; the
 *     positioner takes it in the coordinates of the parent.  The
 *     placement:
 *
 *     TKWAYLAND_POPUP_AT      The top left corner at the anchor point.
 *                             The compositor slides the popup onto the
 *                             output.
 *     TKWAYLAND_POPUP_BELOW   Below the anchor rectangle, left edges
 *                             aligned; above it if there is no room
 *                             below.  A menu that a click or a menubutton
 *                             posts.
 *     TKWAYLAND_POPUP_BESIDE  Right of the anchor rectangle, top edges
 *                             aligned; left of it if there is no room on
 *                             the right.  A cascade beside its parent.
 *
 * Results:
 *     1 if the popup is configured, 0 if the parent has no xdg_surface.
 *
 * Side effects:
 *     Makes the xdg_surface and the xdg_popup of the popup, and dispatches
 *     the popup queue until the first configure, at most 3 roundtrips.
 *
 *----------------------------------------------------------------------
 */

static int
MakeXdgRole(
    TkWaylandPopup *popup)
{
    struct xdg_wm_base *wmBase;
    struct xdg_positioner *positioner;
    struct xdg_surface *parentXdg;
    enum xdg_positioner_anchor anchor = XDG_POSITIONER_ANCHOR_TOP_LEFT;
    enum xdg_positioner_constraint_adjustment adjust;
    int ox = 0, oy = 0, ax, ay, aw, ah, pw = 0, ph = 0;

    parentXdg = popup->parentPopup ? popup->parentPopup->xdgSurface
	    : TkWlGetXdgSurface(popup->parentWin);
    if (parentXdg == NULL || tkWl.wmBase == NULL || tkWl.popupQueue == NULL) {
	return 0;
    }
    if (popup->parentPopup) {
	ox = popup->parentPopup->x;
	oy = popup->parentPopup->y;
    }

    wmBase = (struct xdg_wm_base *) wl_proxy_create_wrapper(tkWl.wmBase);
    if (wmBase == NULL) {
	return 0;
    }
    wl_proxy_set_queue((struct wl_proxy *) wmBase, tkWl.popupQueue);
    popup->xdgSurface = xdg_wm_base_get_xdg_surface(wmBase, popup->surface);
    positioner = xdg_wm_base_create_positioner(wmBase);
    wl_proxy_wrapper_destroy(wmBase);
    xdg_surface_add_listener(popup->xdgSurface, &xdgSurfaceListener, popup);

    /*
     * The anchor rectangle must be inside the parent, and not empty.  A
     * script can post a menu at a point outside its window: then the
     * anchor is the nearest point of the window.
     */

    ax = popup->anchorX - ox;
    ay = popup->anchorY - oy;
    aw = popup->anchorW > 0 ? popup->anchorW : 1;
    ah = popup->anchorH > 0 ? popup->anchorH : 1;
    if (popup->parentPopup) {
	pw = popup->parentPopup->width;
	ph = popup->parentPopup->height;
    } else {
	TkWlGetWindowSize(popup->parentWin, &pw, &ph);
    }
    if (pw > 0 && ph > 0) {
	ax = (ax < 0) ? 0 : (ax > pw - 1) ? pw - 1 : ax;
	ay = (ay < 0) ? 0 : (ay > ph - 1) ? ph - 1 : ay;
	aw = (aw > pw - ax) ? pw - ax : aw;
	ah = (ah > ph - ay) ? ph - ay : ah;
    }
    xdg_positioner_set_size(positioner, popup->width, popup->height);
    xdg_positioner_set_anchor_rect(positioner, ax, ay, aw, ah);
    switch (popup->place) {
    case TKWAYLAND_POPUP_BELOW:
	if (popup->anchorH > 0) {
	    anchor = XDG_POSITIONER_ANCHOR_BOTTOM_LEFT;
	}
	adjust = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y;
	break;
    case TKWAYLAND_POPUP_BESIDE:
	if (popup->anchorW > 0) {
	    anchor = XDG_POSITIONER_ANCHOR_TOP_RIGHT;
	}
	adjust = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y;
	break;
    default:
	adjust = XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X
		| XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y;
	break;
    }
    xdg_positioner_set_anchor(positioner, anchor);
    xdg_positioner_set_gravity(positioner, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(positioner, adjust);

    popup->xdgPopup = xdg_surface_get_popup(popup->xdgSurface, parentXdg,
	    positioner);
    xdg_positioner_destroy(positioner);
    PopupSetShape(popup);	/* The window geometry needs the role. */
    xdg_popup_add_listener(popup->xdgPopup, &xdgPopupListener, popup);
    if (popup->grabSerial && tkWl.seat) {
	xdg_popup_grab(popup->xdgPopup, tkWl.seat, popup->grabSerial);
    }

    /*
     * Until the configure, the place is the anchor point, as for a
     * subsurface.
     */

    popup->x = popup->anchorX;
    popup->y = popup->anchorY;
    if (popup->place == TKWAYLAND_POPUP_BELOW) {
	popup->y += popup->anchorH;
    } else if (popup->place == TKWAYLAND_POPUP_BESIDE) {
	popup->x += popup->anchorW;
    }

    popup->configured = 0;
    popup->dismissed = 0;
    wl_surface_commit(popup->surface);
    {
	int tries;

	/*
	 * A compositor answers the first commit with a configure in one
	 * roundtrip.  The wait has a bound: with no configure after three,
	 * the caller falls back to a subsurface.
	 */

	for (tries = 0; tries < 3 && !popup->configured && !popup->dismissed;
		tries++) {
	    if (wl_display_roundtrip_queue(popupGlobals.wlDisplay,
		    tkWl.popupQueue) < 0) {
		break;
	    }
	}
    }

    /*
     * With TK_WAYLAND_DEBUG_POPUP set, print the request and the place
     * that the compositor chose, for tests/waylandPopup.test.
     */

    if (getenv("TK_WAYLAND_DEBUG_POPUP")) {
	fprintf(stderr, "TKPOPUP place %d anchor %d %d %d %d size %d %d"
		" at %d %d parent %s grab %d\n", popup->place, popup->anchorX,
		popup->anchorY, popup->anchorW, popup->anchorH, popup->width,
		popup->height, popup->x, popup->y,
		popup->parentPopup ? "popup" : "window", popup->grabSerial != 0);
    }
    return popup->configured;
}

/*
 *----------------------------------------------------------------------
 * DestroyXdgRole, RemapXdgRole --
 *
 *     Destroy the xdg objects of a popup.  Remap a popup after a change
 *     of its size or its anchor: a new xdg_popup on the same surface,
 *     with no buffer between the two, as xdg_surface requires.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     DestroyXdgRole destroys the xdg objects of the popup and of its child
 *     popups.  RemapXdgRole makes the role of the popup again, with no grab.
 *
 *----------------------------------------------------------------------
 */

static void
DestroyXdgRole(
    TkWaylandPopup *popup)
{
    TkWaylandPopup *child;

    /*
     * The children go first.  They lose their role (they are not shown
     * until they are posted again) and forget this popup.
     */
    for (child = popupList; child != NULL; child = child->nextPtr) {
	if (child->parentPopup == popup) {
	    DestroyXdgRole(child);
	    child->parentPopup = NULL;
	}
    }
    if (popup->xdgPopup) {
	xdg_popup_destroy(popup->xdgPopup);
	popup->xdgPopup = NULL;
    }
    if (popup->xdgSurface) {
	xdg_surface_destroy(popup->xdgSurface);
	popup->xdgSurface = NULL;
    }
    if (popup->shownCallback) {
	wl_callback_destroy(popup->shownCallback);
	popup->shownCallback = NULL;
    }
    popup->configured = 0;
    popup->shown = 0;
}

/*
 *----------------------------------------------------------------------
 *
 * PopupShownDone, PopupWatchShown --
 *
 *	PopupWatchShown asks for a frame callback with the first buffer of
 *	the xdg role of a popup.  PopupShownDone marks the popup shown when
 *	the compositor has drawn that frame.  Weston aborts when a child
 *	popup comes on a parent popup that it did not draw yet.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets the field shown of the popup.
 *
 *----------------------------------------------------------------------
 */

static void
PopupShownDone(
    void *data,
    struct wl_callback *callback,
    TCL_UNUSED(uint32_t))
{
    TkWaylandPopup *popup = (TkWaylandPopup *) data;

    wl_callback_destroy(callback);
    popup->shownCallback = NULL;
    popup->shown = 1;
}

static const struct wl_callback_listener popupShownListener = {
    PopupShownDone
};

static void
PopupWatchShown(
    TkWaylandPopup *popup)
{
    if (popup->xdgSurface && !popup->shown && !popup->shownCallback) {
	popup->shownCallback = wl_surface_frame(popup->surface);
	wl_callback_add_listener(popup->shownCallback, &popupShownListener,
		popup);
    }
}

static void
RemapXdgRole(
    TkWaylandPopup *popup)
{
    DestroyXdgRole(popup);
    wl_surface_attach(popup->surface, NULL, 0, 0);
    wl_surface_commit(popup->surface);
    popup->grabSerial = 0;	/* A grab needs a new press. */
    MakeXdgRole(popup);
    TkWlMovePopupSurface(popup->surface, popup->x - popup->margin,
	    popup->y - popup->margin);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandXdgPopupCreate --
 *
 *     Create a popup as an xdg_popup, placed by the compositor next to an
 *     anchor rectangle (see MakeXdgRole).  parentPopup is the popup that
 *     a cascade belongs to, else NULL.  grabSerial is the serial of the
 *     press that posts a menu, or 0 for a popup with no grab; a popup
 *     with a grab needs a parent with a grab, or no parent popup.  With
 *     shadow, the buffer has a margin for the shadow of a menu.  A popup
 *     that gets its pixels from TkWaylandPopupPresentPixels has none.
 *
 *     If the parent window is not mapped, the popup is a subsurface at
 *     the anchor point.
 *
 * Results:
 *     The popup, or NULL on failure.  TkWaylandPopupGetPosition gives the
 *     place that the compositor chose.
 *
 * Side effects:
 *     Makes a surface, a buffer, and the xdg role of the popup, and adds the
 *     popup to the list of popups and to the input table of the display.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWaylandPopup *
TkWaylandXdgPopupCreate(
    TkWlWindow *parentWin,
    TkWaylandPopup *parentPopup,
    int place,
    int anchorX, int anchorY, int anchorW, int anchorH,
    int width,
    int height,
    uint32_t grabSerial,
    int shadow)			/* Give the buffer a margin for a shadow. */
{
    TkWaylandPopup *popup;
    WlShmBuffer *buffer;
    int x = anchorX, y = anchorY;

    if (place == TKWAYLAND_POPUP_BELOW) {
	y += anchorH;
    } else if (place == TKWAYLAND_POPUP_BESIDE) {
	x += anchorW;
    }
    if (parentPopup && !parentPopup->xdgPopup) {
	parentPopup = NULL;
    }
    if (!parentPopup && TkWlGetXdgSurface(parentWin) == NULL) {
	return TkWaylandSubsurfaceCreate(parentWin, x, y, width, height);
    }
    if (!popupGlobals.initialized) {
	if (!TkWaylandPopupBindGlobals()) {
	    return NULL;
	}
	popupGlobals.initialized = 1;
    }
    if (parentPopup && !parentPopup->grabSerial) {
	grabSerial = 0;
    }

    popup = (TkWaylandPopup *) calloc(1, sizeof(TkWaylandPopup));
    if (!popup) {
	return NULL;
    }
    popup->nextPtr = popupList;
    popupList = popup;
    popup->parentWin = parentWin;
    popup->parentPopup = parentPopup;
    popup->margin = shadow ? TKWL_POPUP_SHADOW : 0;
    PopupSetSize(popup, width, height);
    popup->place = place;
    popup->anchorX = anchorX;
    popup->anchorY = anchorY;
    popup->anchorW = anchorW;
    popup->anchorH = anchorH;
    popup->grabSerial = grabSerial;
    popup->surfaceMapped = 1;
    popup->shm = popupGlobals.shm;
    wl_list_init(&popup->buffers);
    popup->drawBorder = 1;
    popup->borderR = popup->borderG = popup->borderB = 180;
    popup->borderA = 255;
    popup->drawShadow = 1;

    popup->renderer = TkWaylandPopupCreateRenderer(popup->bw, popup->bh);
    if (!popup->renderer) {
	UnlinkAndFree(popup);
	return NULL;
    }
    TkWaylandPopupRendererClear(popup->renderer, 0, 0, 0, 0);
    popup->surface = wl_compositor_create_surface(popupGlobals.compositor);
    PopupMakeViewport(popup);
    if (!popup->surface || !MakeXdgRole(popup)) {
	DEBUG_LOG("TkWaylandXdgPopupCreate: no xdg_popup");
	DestroyXdgRole(popup);
	if (popup->viewport) {
	    wp_viewport_destroy(popup->viewport);
	}
	if (popup->surface) {
	    wl_surface_destroy(popup->surface);
	}
	TkWaylandPopupDestroyRenderer(popup->renderer);
	UnlinkAndFree(popup);
	return TkWaylandSubsurfaceCreate(parentWin, x, y, width, height);
    }
    TkWlAddPopupSurface(popup->surface, parentWin, popup->x - popup->margin,
	    popup->y - popup->margin);

    buffer = TkWaylandPopupCreateShmBuffer(popupGlobals.shm, popup->bw, popup->bh);
    if (buffer) {
	wl_list_insert(&popup->buffers, &buffer->link);
	popup->buffer_count = 1;
	popup->current_buffer = buffer;
	TkWaylandPopupCopyPixelsToBuffer(popup, buffer);
	TkWaylandPopupAttachBuffer(popup, buffer);
    }
    DEBUG_LOG("TkWaylandXdgPopupCreate: %p at (%d,%d) size %dx%d grab %u",
	    (void *) popup, popup->x, popup->y, width, height, grabSerial);
    return popup;
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupSetDoneProc, TkWaylandPopupGetRequest,
 * TkWaylandPopupIsXdg --
 *
 *     Set the procedure that runs when the compositor closes a popup.
 *     Give the place that Tk asked for: the anchor point of an
 *     xdg_popup, which the compositor can move.  Tell whether a popup is
 *     an xdg_popup, and whether a popup can be the parent of a popup now.
 *
 * Results:
 *     TkWaylandPopupGetRequest gives the place in *xPtr and *yPtr.
 *     TkWaylandPopupIsXdg gives 1 for an xdg_popup, else 0.
 *     TkWaylandPopupIsShown gives 0 for an xdg_popup that the compositor
 *     did not draw yet, else 1.
 *
 * Side effects:
 *     TkWaylandPopupSetDoneProc sets the procedure of the popup.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupSetDoneProc(
    TkWaylandPopup *popup,
    void (*proc)(void *clientData),
    void *clientData)
{
    if (popup) {
	popup->doneProc = proc;
	popup->doneData = clientData;
    }
}

MODULE_SCOPE void
TkWaylandPopupGetRequest(
    TkWaylandPopup *popup,
    int *xOut,
    int *yOut)
{
    if (popup && popup->xdgPopup) {
	*xOut = popup->anchorX;
	*yOut = popup->anchorY;
    } else {
	TkWaylandPopupGetPosition(popup, xOut, yOut);
    }
}

MODULE_SCOPE int
TkWaylandPopupIsXdg(
    TkWaylandPopup *popup)
{
    return popup && popup->xdgPopup;
}

MODULE_SCOPE int
TkWaylandPopupIsShown(
    TkWaylandPopup *popup)
{
    return popup && (!popup->xdgPopup || popup->shown);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupDestroy --
 *
 *     Destroy a subsurface popup and free all resources.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Releases all Wayland objects and frees memory.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupDestroy(
    TkWaylandPopup *popup)
{
    if (popup == NULL) {
        return;
    }

    DEBUG_LOG("TkWaylandPopupDestroy: destroying popup %p", (void *)popup);

    if (popup->drawing) {
        TkWaylandPopupEndDraw(popup);
    }

    /*
     * Destroy all SHM buffers.
     */
    if (!wl_list_empty(&popup->buffers)) {
        WlShmBuffer *buffer, *tmp;

        wl_list_for_each_safe(buffer, tmp, &popup->buffers, link) {
            wl_list_remove(&buffer->link);
            wl_list_init(&buffer->link);
            TkWaylandPopupDestroyShmBuffer(buffer);
        }

        wl_list_init(&popup->buffers);
    }

    popup->buffer_count = 0;
    popup->current_buffer = NULL;
    popup->pending_buffer = NULL;

    /*
     * Destroy renderer.
     */
    if (popup->renderer) {
        TkWaylandPopupDestroyRenderer(popup->renderer);
        popup->renderer = NULL;
    }

    /*
     * During application shutdown, the Wayland connection may already
     * have been torn down. Avoid issuing protocol requests in that case.
     */
    if (popup->surface) {
	TkWlRemovePopupSurface(popup->surface);
    }
    if (!shutdownInProgress) {
	DestroyXdgRole(popup);
        if (popup->subsurface) {
            wl_subsurface_destroy(popup->subsurface);
        }
        if (popup->viewport) {
            wp_viewport_destroy(popup->viewport);
        }
        if (popup->surface) {
            wl_surface_destroy(popup->surface);
        }
    }
    popup->viewport = NULL;

    popup->subsurface = NULL;
    popup->surface = NULL;

    UnlinkAndFree(popup);
}

/*
 *----------------------------------------------------------------------
 *
 * UnlinkAndFree --
 *
 *	Removes a popup from popupList, makes its children forget it, and
 *	frees it.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Frees popup.
 *
 *----------------------------------------------------------------------
 */

static void
UnlinkAndFree(
    TkWaylandPopup *popup)
{
    TkWaylandPopup **linkPtr, *child;

    for (linkPtr = &popupList; *linkPtr; linkPtr = &(*linkPtr)->nextPtr) {
	if (*linkPtr == popup) {
	    *linkPtr = popup->nextPtr;
	    break;
	}
    }
    for (child = popupList; child != NULL; child = child->nextPtr) {
	if (child->parentPopup == popup) {
	    child->parentPopup = NULL;
	}
    }
    free(popup);
}

/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupBeginDraw --
 *
 *     Prepare the popup for drawing using the NanoVG context.
 *
 * Results:
 *     TCL_OK on success, TCL_ERROR on failure.
 *
 * Side effects:
 *     Sets up the NanoVG frame for drawing.
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE int
TkWaylandPopupBeginDraw(TkWaylandPopup *popup)
{
    if (!popup) {
        DEBUG_LOG("TkWaylandPopupBeginDraw: NULL popup");
        return TCL_ERROR;
    }

    if (!popup->renderer) {
        DEBUG_LOG("TkWaylandPopupBeginDraw: no renderer");
        return TCL_ERROR;
    }

    if (!popup->renderer->vg) {
        DEBUG_LOG("TkWaylandPopupBeginDraw: no renderer");
        return TCL_ERROR;
    }

    if (!popupGlobals.mainWindow) {
        DEBUG_LOG("TkWaylandPopupBeginDraw: no main window for context");
        return TCL_ERROR;
    }
    if (!popup->renderer->target) {
        DEBUG_LOG("TkWaylandPopupBeginDraw: no target on renderer");
        return TCL_ERROR;
    }

    /*
     * Clear to fully transparent before every frame.
     * This prevents any window border or previous content from
     * bleeding through.  Then bind this popup's own offscreen target.
     */
    TkWlRClearTarget(popup->renderer->vg, popup->renderer->target,
            TkWlRGBA(0, 0, 0, 0));
    TkWlRBindTarget(popup->renderer->vg, popup->renderer->target);
    /* Begin the frame. */
    TkWlRBeginFrame(popup->renderer->vg, popup->width + 2 * popup->margin,
	    popup->height + 2 * popup->margin, popup->scale);
    TkWlRTranslate(popup->renderer->vg, (float) popup->margin,
	    (float) popup->margin);
    popup->drawing = 1;

    return TCL_OK;
}

/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupDrawBorderWithShadow --
 *
 *     Draw a consistent thin hairline border around the popup with
 *     a subtle shadow effect. Borders are inset by 1 pixel so they
 *     show up on all sides.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Draws a 1px border around all edges with subtle shadow.
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupDrawBorderWithShadow(
    TkWaylandPopup *popup)
{
    if (!popup || !popup->renderer || !popup->renderer->vg) {
        return;
    }

    /* Skip if border drawing is disabled. */
    if (!popup->drawBorder) {
        return;
    }

    TkWlRenderer *vg = popup->renderer->vg;
    float w = (float)popup->width;
    float h = (float)popup->height;

    if (popup->margin > 0) {
	/*
	 * A popup with a shadow: a crisp edge of one pixel on the rounded
	 * edge.  On a dark background the edge is white at 15%, else black
	 * at 12%.  The shadow is drawn first, by TkWaylandPopupDrawFrame.
	 */
	TkWlRBeginPath(vg);
	TkWlRRoundedRect(vg, 0.5f, 0.5f, w - 1.0f, h - 1.0f,
		TKWL_POPUP_RADIUS - 0.5f);
	TkWlRStrokeWidth(vg, 1.0f);
	TkWlRStrokeColor(vg, popup->darkFrame
		? TkWlRGBA(255, 255, 255, 38) : TkWlRGBA(0, 0, 0, 31));
	TkWlRStroke(vg);
	return;
    }

    TkWlRSave(vg);

    /*
     * Draw a thin consistent hairline border, inset 1 full pixel from
     * the surface edge (so it isn't lost when the shadow is drawn at
     * the true outer edge below).
     *
     * The path is placed at *.5 coordinates rather than integer ones.
     * NanoVG centers a stroke on its path, so a 1px stroke on an
     * integer-aligned path (e.g. y = 1.0) straddles two pixel rows and
     * anti-aliases into a blurry ~2px smear. Aligning the path to a
     * half-pixel (y = 1.5) makes the full-weight coverage land on a
     * single pixel row/column, giving a crisp hairline.
     */
    TkWlRStrokeColor(vg, TkWlRGBA(popup->borderR, popup->borderG,
                               popup->borderB, popup->borderA));
    TkWlRStrokeWidth(vg, 1.0f);
    TkWlRBeginPath(vg);
    TkWlRRect(vg, 1.5f, 1.5f, w - 3.0f, h - 3.0f);
    TkWlRStroke(vg);

    /*
     * Subtle shadow along the bottom and right edges. This is drawn at
     * the true outer edge of the surface (w-0.5 / h-0.5), one pixel
     * further out than the border above, so it reads as a soft drop
     * shadow cast *beyond* the border rather than an overlapping
     * second stroke painted on the same pixels as the border itself.
     */
    if (popup->drawShadow) {
        /* Bottom shadow - subtle, at the true outer edge. */
        TkWlRStrokeColor(vg, TkWlRGBA(0, 0, 0, 25));
        TkWlRStrokeWidth(vg, 1.0f);
        TkWlRBeginPath(vg);
        TkWlRMoveTo(vg, 2.0f, h - 0.5f);
        TkWlRLineTo(vg, w - 2.0f, h - 0.5f);
        TkWlRStroke(vg);

        /* Right shadow - subtle, at the true outer edge. */
        TkWlRStrokeColor(vg, TkWlRGBA(0, 0, 0, 20));
        TkWlRStrokeWidth(vg, 1.0f);
        TkWlRBeginPath(vg);
        TkWlRMoveTo(vg, w - 0.5f, 2.0f);
        TkWlRLineTo(vg, w - 0.5f, h - 2.0f);
        TkWlRStroke(vg);
    }

    TkWlRRestore(vg);

    DEBUG_LOG("TkWaylandPopupDrawBorderWithShadow: drew consistent border at (0,0) %dx%d",
              popup->width, popup->height);
}

/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupDrawFrame --
 *
 *     Draw the background of a popup: for a popup with a shadow, the
 *     shadow and then a rounded fill; else a plain fill.  The shadow is
 *     a stack of rounded rectangles, each one half a pixel larger than
 *     the one inside it and at a low alpha, so that the dark adds up near the
 *     edge and fades out.  Sixteen layers give a blur of 8 pixels and
 *     18% at the edge.  The stack is lower by TKWL_SHADOW_DROP (2), so
 *     the shadow is wider at the bottom.
 *
 * Results:
 *     The radius of the corners: 0 for a plain popup.
 *
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE int
TkWaylandPopupDrawFrame(
    TkWaylandPopup *popup,
    TkWlColor bg)
{
    TkWlRenderer *vg;
    TkWlColor shadow;
    float w, h, r;
    int i;

    if (!popup || !popup->renderer || !popup->renderer->vg) {
	return 0;
    }
    vg = popup->renderer->vg;
    w = (float) popup->width;
    h = (float) popup->height;
    if (popup->margin <= 0) {
	TkWlRBeginPath(vg);
	TkWlRRect(vg, 0, 0, w, h);
	TkWlRFillColor(vg, bg);
	TkWlRFill(vg);
	return 0;
    }
    r = TKWL_POPUP_RADIUS;
    popup->darkFrame = (0.299f * bg.r + 0.587f * bg.g + 0.114f * bg.b) < 0.5f;
    shadow.r = shadow.g = shadow.b = 0.0f;
    shadow.a = TKWL_SHADOW_ALPHA;
    for (i = TKWL_SHADOW_LAYERS; i >= 1; i--) {
	TkWlRBeginPath(vg);
	float d = i * 0.5f;

	TkWlRRoundedRect(vg, -d, -d + TKWL_SHADOW_DROP, w + 2 * d,
		h + 2 * d, r + d);
	TkWlRFillColor(vg, shadow);
	TkWlRFill(vg);
    }
    TkWlRBeginPath(vg);
    TkWlRRoundedRect(vg, 0, 0, w, h, r);
    TkWlRFillColor(vg, bg);
    TkWlRFill(vg);
    return TKWL_POPUP_RADIUS;
}

/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupSetBorder --
 *
 *     Configure the popup border appearance.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Sets border color and enabled state.
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupSetBorder(
    TkWaylandPopup *popup,
    int enabled,
    unsigned char r,
    unsigned char g,
    unsigned char b,
    unsigned char a,
    int shadow)
{
    if (!popup) return;

    popup->drawBorder = enabled;
    popup->borderR = r;
    popup->borderG = g;
    popup->borderB = b;
    popup->borderA = a;
    popup->drawShadow = shadow;

    DEBUG_LOG("TkWaylandPopupSetBorder: border %s, color=(%d,%d,%d,%d), shadow=%d",
              enabled ? "enabled" : "disabled", r, g, b, a, shadow);
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupPruneBuffers --
 *
 *     Destroy idle SHM buffers whose size no longer matches the popup.
 *     Resizing used to leave every buffer of every earlier size on the
 *     popup's list for the life of the popup.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Frees buffers other than keep and the current buffer.  Destroying
 *     a wl_buffer the compositor still shows is legal: the committed
 *     content stays until the next commit.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupPruneBuffers(
    TkWaylandPopup *popup,
    WlShmBuffer *keep)
{
    WlShmBuffer *b, *tmp;

    wl_list_for_each_safe(b, tmp, &popup->buffers, link) {
        if (b == keep || b == popup->current_buffer) {
            continue;
        }
        if (b->width == popup->bw && b->height == popup->bh) {
            continue;
        }
        wl_list_remove(&b->link);
        popup->buffer_count--;
        TkWaylandPopupDestroyShmBuffer(b);
    }
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupFlushPixels --
 *
 *     Copy the renderer's pixels (top row first, RGBA) into a free SHM
 *     buffer of the popup's size and commit it, creating a buffer if
 *     all are in use.  Shared by EndDraw and PresentPixels.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Attaches and commits the surface and commits the parent.
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupFlushPixels(
    TkWaylandPopup *popup)
{
    WlShmBuffer *buffer = NULL, *b;

    wl_list_for_each(b, &popup->buffers, link) {
        if (!b->in_use && b->width == popup->bw
                && b->height == popup->bh) {
            buffer = b;
            break;
        }
    }

    if (!buffer && popup->shm) {
        buffer = TkWaylandPopupCreateShmBuffer(popup->shm, popup->bw,
                popup->bh);
        if (buffer) {
            wl_list_insert(&popup->buffers, &buffer->link);
            popup->buffer_count++;
        }
    }

    if (buffer && buffer->data) {
        TkWaylandPopupCopyPixelsToBuffer(popup, buffer);

        if (popup->surface
		&& (!popup->xdgSurface || popup->configured)) {
            PopupApplyScale(popup);
            PopupWatchShown(popup);
            wl_surface_attach(popup->surface, buffer->buffer, 0, 0);
            wl_surface_damage(popup->surface, 0, 0,
		    popup->width + 2 * popup->margin,
                    popup->height + 2 * popup->margin);
            wl_surface_commit(popup->surface);
            buffer->in_use = 1;
            popup->current_buffer = buffer;
        }
        TkWaylandPopupPruneBuffers(popup, buffer);

        /* The subsurface is synchronized: it applies on a parent commit. */
        if (popup->parentSurface) {
            wl_surface_damage(popup->parentSurface, popup->x, popup->y,
                    popup->width, popup->height);
            wl_surface_commit(popup->parentSurface);
        }
    } else {
        DEBUG_LOG("TkWaylandPopupFlushPixels: no buffer available");
    }
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupOverlayBorder --
 *
 *     Software equivalent of TkWaylandPopupDrawBorderWithShadow for
 *     popups whose pixels are supplied by TkWaylandPopupPresentPixels
 *     instead of being drawn with NanoVG (override-redirect toplevels).
 *     It reproduces the menu geometry exactly: a 1px hairline in the
 *     border color inset 1px from the surface edge (pixel row/column 1
 *     and h-2/w-2), plus a faint black shadow on the outermost bottom
 *     row (alpha 25) and right column (alpha 20), each stopping 2px
 *     short of the corners.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Modifies the renderer's pixels (R,G,B,A byte order, opaque).
 *----------------------------------------------------------------------
 */

static void
TkWaylandPopupBlendPixel(
    unsigned char *p,
    unsigned char r,
    unsigned char g,
    unsigned char b,
    unsigned int a)
{
    p[0] = (unsigned char)((p[0] * (255 - a) + r * a) / 255);
    p[1] = (unsigned char)((p[1] * (255 - a) + g * a) / 255);
    p[2] = (unsigned char)((p[2] * (255 - a) + b * a) / 255);
}

static void
TkWaylandPopupOverlayBorder(
    TkWaylandPopup *popup)
{
    SoftRenderer *r = popup->renderer;
    int w = r->width, h = r->height, i;
    unsigned char *base = r->pixels;
    size_t stride = (size_t) r->stride;

    if (!popup->drawBorder || w < 4 || h < 4) {
        return;
    }

    /* Hairline border, inset by one pixel. */
    for (i = 1; i <= w - 2; i++) {
        TkWaylandPopupBlendPixel(base + stride * 1 + i * 4,
                popup->borderR, popup->borderG, popup->borderB,
                popup->borderA);
        TkWaylandPopupBlendPixel(base + stride * (h - 2) + i * 4,
                popup->borderR, popup->borderG, popup->borderB,
                popup->borderA);
    }
    for (i = 2; i <= h - 3; i++) {
        TkWaylandPopupBlendPixel(base + stride * i + 1 * 4,
                popup->borderR, popup->borderG, popup->borderB,
                popup->borderA);
        TkWaylandPopupBlendPixel(base + stride * i + (w - 2) * 4,
                popup->borderR, popup->borderG, popup->borderB,
                popup->borderA);
    }

    /* Shadow on the outermost bottom row and right column. */
    if (popup->drawShadow) {
        for (i = 2; i <= w - 3; i++) {
            TkWaylandPopupBlendPixel(base + stride * (h - 1) + i * 4,
                    0, 0, 0, 25);
        }
        for (i = 2; i <= h - 3; i++) {
            TkWaylandPopupBlendPixel(base + stride * i + (w - 1) * 4,
                    0, 0, 0, 20);
        }
    }
}

/*
 *----------------------------------------------------------------------
 * TkWaylandPopupPresentPixels --
 *
 *     Show an externally rendered image in the popup.  The image is
 *     RGBA, top row first (TkWlRReadTarget).  If its size differs from the popup (HiDPI backing
 *     store) it is box-filtered down to the popup size.  This is how an
 *     override-redirect toplevel, whose widgets draw into the backing
 *     store of its hidden Wayland window, gets onto the screen.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Overwrites the renderer's pixels and commits the surfaces.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupPresentPixels(
    TkWaylandPopup *popup,
    const unsigned char *src,
    int srcW,
    int srcH)
{
    SoftRenderer *r;
    int dw, dh, x, y;
    unsigned char *dst;

    if (!popup || !src || srcW <= 0 || srcH <= 0 || !popup->renderer
            || !popup->renderer->pixels) {
        return;
    }
    r = popup->renderer;
    dw = popup->bw;
    dh = popup->bh;
    if (r->width != dw || r->height != dh) {
        return;                         /* Mid-resize; the next frame fits. */
    }

    dst = r->pixels;
    for (y = 0; y < dh; y++) {
        /* Rows of the source, counted from the top, covered by row y. */
        int t0 = (int)((long) y * srcH / dh);
        int t1 = (int)(((long) (y + 1) * srcH + dh - 1) / dh);

        if (t1 <= t0) {
            t1 = t0 + 1;
        }
        if (t1 > srcH) {
            t1 = srcH;
        }
        for (x = 0; x < dw; x++) {
            int l0 = (int)((long) x * srcW / dw);
            int l1 = (int)(((long) (x + 1) * srcW + dw - 1) / dw);
            unsigned long sum[3] = {0, 0, 0};
            int n = 0, tx, ty;

            if (l1 <= l0) {
                l1 = l0 + 1;
            }
            if (l1 > srcW) {
                l1 = srcW;
            }
            for (ty = t0; ty < t1; ty++) {
                const unsigned char *row =
                        src + (size_t)ty * srcW * 4;

                for (tx = l0; tx < l1; tx++) {
                    sum[0] += row[tx * 4];
                    sum[1] += row[tx * 4 + 1];
                    sum[2] += row[tx * 4 + 2];
                    n++;
                }
            }
            dst[0] = (unsigned char)(sum[0] / n);
            dst[1] = (unsigned char)(sum[1] / n);
            dst[2] = (unsigned char)(sum[2] / n);
            dst[3] = 255;       /* Override-redirect windows are opaque. */
            dst += 4;
        }
    }

    /* Same border and drop shadow that menus get. */
    TkWaylandPopupOverlayBorder(popup);
    TkWaylandPopupFlushPixels(popup);
}

/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupEndDraw --
 *
 *     Finish drawing and update the popup surface with the SHM buffer.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Ends the NanoVG frame and attaches the buffer to the surface.
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupEndDraw(TkWaylandPopup *popup)
{
    if (!popup || !popup->drawing) {
        return;
    }

    if (popup->renderer && popup->renderer->vg) {
        TkWlREndFrame(popup->renderer->vg);
        popup->drawing = 0;

        /* Read the pixels, from the top row down. */
        if (popup->renderer->pixels) {
            TkWlRReadTarget(popup->renderer->vg, popup->renderer->target,
                    0, 0, popup->bw, popup->bh,
                    popup->renderer->pixels);
        }

        /* Unbind our target. */
        TkWlRBindTarget(popup->renderer->vg, NULL);
    }

    TkWaylandPopupFlushPixels(popup);

    DEBUG_LOG("TkWaylandPopupEndDraw: ended drawing");
}

/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupGetRenderer --
 *
 *     Return the popup's renderer.
 *
 * Results:
 *     The renderer, or NULL.
 *
 * Side effects:
 *     None.
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE TkWlRenderer *
TkWaylandPopupGetRenderer(TkWaylandPopup *popup)
{
    if (!popup || !popup->renderer) {
        return NULL;
    }
    return popup->renderer->vg;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandPopupGetSize --
 *
 *     Get the size of a popup.
 *
 * Results:
 *     Sets widthOut and heightOut to the popup's dimensions.
 *
 * Side effects:
 *     None.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupGetSize(
    TkWaylandPopup *popup,
    int *widthOut,
    int *heightOut)
{
    if (!popup) {
        if (widthOut) *widthOut = 0;
        if (heightOut) *heightOut = 0;
        return;
    }
    if (widthOut) *widthOut = popup->width;
    if (heightOut) *heightOut = popup->height;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandPopupGetPosition --
 *
 *     Get the position of a popup.
 *
 * Results:
 *     Sets xOut and yOut to the popup's position.
 *
 * Side effects:
 *     None.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupGetPosition(
    TkWaylandPopup *popup,
    int *xOut,
    int *yOut)
{
    if (!popup) {
        if (xOut) *xOut = 0;
        if (yOut) *yOut = 0;
        return;
    }
    if (xOut) *xOut = popup->x;
    if (yOut) *yOut = popup->y;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandSubsurfacePlaceAbove --
 *
 *     Place a subsurface above another in the stacking order.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Changes stacking order.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandSubsurfacePlaceAbove(
    TkWaylandPopup *popup,
    TkWaylandPopup *sibling)
{
    if (!popup || !popup->subsurface) return;

    /*
     * The sibling argument of wl_subsurface.place_above must be a valid
     * surface (the parent or a sibling); NULL is a protocol error that
     * kills the connection.  With no sibling, stack directly above the
     * parent.
     */
    if (sibling && sibling->surface) {
        wl_subsurface_place_above(popup->subsurface, sibling->surface);
    } else if (popup->parentSurface) {
        wl_subsurface_place_above(popup->subsurface, popup->parentSurface);
    } else {
        return;
    }

    if (popup->parentSurface) {
        wl_surface_commit(popup->parentSurface);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandSubsurfaceReconfigure --
 *
 *     Reconfigure a subsurface (move/resize).
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Updates position and size of the subsurface.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandSubsurfaceReconfigure(
    TkWaylandPopup *popup,
    int x,
    int y,
    int width,
    int height)
{
    if (!popup) return;

    DEBUG_LOG("TkWaylandSubsurfaceReconfigure: new pos=(%d,%d) size=%dx%d",
              x, y, width, height);

    popup->x = x;
    popup->y = y;
    PopupSetSize(popup, width, height);

    /* Recreate renderer with new size. */
    if (popup->renderer) {
        TkWaylandPopupDestroyRenderer(popup->renderer);
        popup->renderer = TkWaylandPopupCreateRenderer(popup->bw, popup->bh);
        if (popup->renderer) {
            TkWaylandPopupRendererClear(popup->renderer, 0, 0, 0, 0);
        }
    }

    if (popup->subsurface) {
        wl_subsurface_set_position(popup->subsurface, x, y);
    }
    if (popup->xdgPopup) {
	/*
	 * A new place for an override-redirect window: a new point
	 * anchor.  The compositor gives the new place in the configure.
	 */

	popup->anchorX = x;
	popup->anchorY = y;
	popup->anchorW = popup->anchorH = 0;
	popup->place = TKWAYLAND_POPUP_AT;
	RemapXdgRole(popup);
    }

    /* Create a new buffer for the new size. */
    if (popup->shm && width > 0 && height > 0) {
        WlShmBuffer *buffer = TkWaylandPopupCreateShmBuffer(
            popup->shm, popup->bw, popup->bh);
        if (buffer) {
            wl_list_insert(&popup->buffers, &buffer->link);
            popup->buffer_count++;

            /* Copy renderer pixels to buffer. */
            if (popup->renderer) {
                TkWaylandPopupCopyPixelsToBuffer(popup, buffer);
            }

            TkWaylandPopupAttachBuffer(popup, buffer);
            TkWaylandPopupPruneBuffers(popup, buffer);
        }
    }

    if (popup->parentSurface) {
        wl_surface_commit(popup->parentSurface);
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandPopupDestroyAll --
 *
 *     Called by the shutdown before the connection to the compositor
 *     closes.  Destroys the objects of the compositor of each popup, the
 *     children first.  The popups themselves stay: the menus and the
 *     windows that own them free them later.
 *
 * Results:
 *     None.
 *
 * Side effects:
 *     Destroys the xdg roles, subsurfaces, viewports, and surfaces.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandPopupDestroyAll(void)
{
    TkWaylandPopup *popup;

    for (popup = popupList; popup != NULL; popup = popup->nextPtr) {
	if (popup->surface) {
	    TkWlRemovePopupSurface(popup->surface);
	}
	DestroyXdgRole(popup);
	if (popup->subsurface) {
	    wl_subsurface_destroy(popup->subsurface);
	    popup->subsurface = NULL;
	}
	if (popup->viewport) {
	    wp_viewport_destroy(popup->viewport);
	    popup->viewport = NULL;
	}
	if (popup->surface) {
	    wl_surface_destroy(popup->surface);
	    popup->surface = NULL;
	}
    }
}
/*
 *---------------------------------------------------------------------------
 *
 * TkWaylandPopupResize --
 *
 *     Attempt to resize an existing subsurface popup.
 *
 * Results:
 *     TCL_OK on success, TCL_ERROR on failure.
 *
 * Side effects:
 *     Recreates renderer and buffers with new size.
 *---------------------------------------------------------------------------
 */

MODULE_SCOPE int
TkWaylandPopupResize(
    TkWaylandPopup *popup,
    int width,
    int height)
{
    if (!popup || width <= 0 || height <= 0) {
        return TCL_ERROR;
    }

    DEBUG_LOG("TkWaylandPopupResize: resizing to %dx%d", width, height);

    PopupSetSize(popup, width, height);

    /* Recreate renderer with new size. */
    if (popup->renderer) {
        TkWaylandPopupDestroyRenderer(popup->renderer);
        popup->renderer = TkWaylandPopupCreateRenderer(popup->bw, popup->bh);
        if (popup->renderer) {
            TkWaylandPopupRendererClear(popup->renderer, 0, 0, 0, 0);
        }
    }
    if (popup->xdgPopup) {
	/* The positioner has the size: place the popup again. */
	RemapXdgRole(popup);
    }

    /* Create a new buffer for the new size. */
    if (popup->shm) {
        WlShmBuffer *buffer = TkWaylandPopupCreateShmBuffer(
            popup->shm, popup->bw, popup->bh);
        if (buffer) {
            wl_list_insert(&popup->buffers, &buffer->link);
            popup->buffer_count++;

            /* Copy renderer pixels to buffer. */
            if (popup->renderer) {
                TkWaylandPopupCopyPixelsToBuffer(popup, buffer);
            }

            TkWaylandPopupAttachBuffer(popup, buffer);
            TkWaylandPopupPruneBuffers(popup, buffer);
            if (popup->parentSurface) {
                wl_surface_commit(popup->parentSurface);
            }
            return TCL_OK;
        }
    }

    return TCL_ERROR;
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
