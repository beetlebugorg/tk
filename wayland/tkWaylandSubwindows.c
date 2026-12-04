/*
 * tkWaylandSubwindows.c --
 *
 *	This module implements subwindow clipping regions for the Wayland port
 *	of Tk.  It computes the clip mask of each window: a list of
 *	rectangles.  The device of the renderer keeps the drawing of the
 *	window out of them (TkWlRClipMask).
 *
 * Copyright © 2026 Marc Culler
 *
 * See the file "license.terms" for information on usage and redistribution of
 * this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

/* Debugging.
#define DEBUG_CHANNEL stdout
#define DEBUG_LABEL "subwindows"
*/

#include "tkInt.h"
#include "tkWaylandInt.h"
#include <math.h>

/*
 * The design of Tk takes advantage of a number of features provided by X11,
 * and expects these features to be replicated by any port to a different
 * windowing system.  One such feature is that X11 provides a clipping region
 * for each widget which masks the bounding box of any other widget displayed
 * inside of it.  This allows redrawing a widget without having to redraw all
 * of its descendents and siblings in the widget hierarchy.  While X11 and Tk
 * maintain independent hierarchies, Tk keeps its hierarchy in sync with the
 * X11 hierarchy.  (Tk adds a small amount of extra flexibility, allowing
 * a widget to be displayed inside of a sibling widget which is lower
 * in the stacking order.)
 *
 * Therefore, Tk assumes that any widget can be drawn at any time without
 * redrawing any other widget.  For example, a ttk::frame redraws itself
 * whenever a <Leave> or <Enter> event is received.  Without the clipping,
 * every <Leave> or <Enter> event would cause the ttk::frame to paint over all
 * of the widgets displayed inside of it with the background color of the
 * frame.
 *
 * This file contains an implementation of subwindow clipping regions for the
 * Wayland port of Tk.  It computes the rectangles of the clip mask of each
 * window, and gives them to the device of the renderer before the end of
 * each frame (TkWlRClipMask).  The GL device (tkWaylandRenderGL.c) uses
 * the OpenGL depth buffer associated to the backing store framebuffer of a
 * toplevel.  (This requires
 * modifying nanoVG to ensure that an external framebuffer always has a depth
 * buffer.)  Before drawing any widget, rectangles corresponding to the
 * widget's clipping region are drawn at height z=-0.5 (depth 0.25), causing
 * them to have smaller depth than the plane z=0 (depth 0.25), where nanoVG
 * does all of its drawing.  The color buffer is disabled while drawing these
 * rectangles but the depth buffer is enabled, so every fragment inside a
 * clipping rectange in the plane z=0 ends up above a fragment at a lower
 * depth.  Before calling nvgEndFrame the GL_LEQUAL depth test is enabled.
 * This causes every nanoVG fragment inside of a clipping rectangle * to be
 * discarded when the nanoVG fragment shader runs. (So this requires another
 * modification to nanoVG to to prevent it from disabling the depth buffer
 * when drawing.)
 *
 * Each Tk window keeps the rectangles of its clip mask, in pixels of the
 * backing store, and computes them again when its clipDirty flag is set.
 */

/*
 *----------------------------------------------------------------------
 *
 * tkWaylandInitClipMask --
 *
 *	Starts the clip mask of a window: the first draw computes it.  This
 *	function is called once per Tk window.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets the clipDirty flag of winPtr.
 *
 *----------------------------------------------------------------------
 */

void tkWaylandInitClipMask(TkWindow *winPtr) {
    if (!winPtr || !winPtr->privatePtr) return;
    winPtr->privatePtr->clipDirty = 1;
}

/*
 *----------------------------------------------------------------------
 *
 * tkWaylandInvalidateClipRects --
 *
 *	Marks the clipping rectangles for a window and its ancestors and
 *	siblings as dirty, forcing them to be recomputed before the next
 *	draw.  This should be called whenever the window's geometry or
 *	stacking order changes.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets the clipDirty flag on winPtr, its ancestors, and its siblings.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
tkWaylandInvalidateClipRects(TkWindow *winPtr)
{
    if (!winPtr) return;
    if (winPtr->privatePtr) {
        winPtr->privatePtr->clipDirty = 1;
    }
    TkWindow *parent = winPtr->parentPtr;
    while (parent) {
        if (parent->privatePtr) {
            parent->privatePtr->clipDirty = 1;
        }
        if (Tk_IsTopLevel(parent)) break;
        parent = parent->parentPtr;
    }
    if (winPtr->parentPtr) {
        for (TkWindow *sib = winPtr->parentPtr->childList; sib; sib = sib->nextPtr) {
            if (sib != winPtr && sib->privatePtr) {
                sib->privatePtr->clipDirty = 1;
            }
        }
    }
}

/*
 *----------------------------------------------------------------------
 *
 * tkWaylandInvalidateClipRectsForTree --
 *
 *	Marks the clipping rectangles for an entire subtree of windows as
 *	dirty, forcing them to be recomputed before the next draw.  This
 *	should be called when a major geometry change affects many windows.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Sets the clipDirty flag on winPtr and all of its descendants.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
tkWaylandInvalidateClipRectsForTree(TkWindow *winPtr)
{
    TkWindow *child;
    if (!winPtr) return;
    if (winPtr->flags & TK_ALREADY_DEAD) return;
    if (winPtr->privatePtr) winPtr->privatePtr->clipDirty = 1;
    for (child = winPtr->childList; child; ) {
        TkWindow *next = child->nextPtr;
        if (child->parentPtr == winPtr && !(child->flags & TK_ALREADY_DEAD)) {
            tkWaylandInvalidateClipRectsForTree(child);
        }
        child = next;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * SnapClip --
 *
 *	Moves each edge of a clip rectangle in framebuffer pixels to the
 *	nearest whole pixel.  At a scale such as 1.5 an edge can fall in the
 *	middle of a pixel.  The scissor then covers that pixel in part, and
 *	two widgets or two lines of a text that share it both draw into it.
 *	The result then depends on the order of the draws, and old pieces
 *	stay on the screen.  TkWaylandSnapRect moves the edges of filled
 *	rectangles to the same pixels.
 *
 *----------------------------------------------------------------------
 */

static clipRect
SnapClip(
    clipRect r)
{
    float x0 = roundf(r.x), y0 = roundf(r.y);
    float x1 = roundf(r.x + r.w), y1 = roundf(r.y + r.h);

    return (clipRect) {.x = x0, .y = y0, .w = x1 - x0, .h = y1 - y0};
}

/*
 *----------------------------------------------------------------------
 *
 * getBounds --
 *
 *	Computes the absolute coordinates (in the toplevel's coordinate
 *	system) of a window, scaled by the content scale factor.
 *
 * Results:
 *	Returns a clipRect structure with x, y, w, h fields.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

static inline clipRect
getBounds(
    TkWindow *winPtr,
    float scale)
{
    TkWindow *winPtr2 = winPtr;
    float x = 0, y = 0;
    while (!Tk_IsTopLevel(winPtr2)) {
        x += winPtr2->changes.x;
	y += winPtr2->changes.y;
	winPtr2 = winPtr2->parentPtr;
    }
    return SnapClip((clipRect) {
        .x = scale * x,
	.y = scale * y,
	.w = scale * Tk_Width(winPtr),
	.h = scale * Tk_Height(winPtr)});
}

/*
 *----------------------------------------------------------------------
 *
 * disjoint --
 *
 *	Determines whether two axis-aligned rectangles are disjoint.
 *
 * Results:
 *	Returns 1 (true) if the rectangles do not overlap, 0 (false) otherwise.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

static bool disjoint(
    clipRect a,
    clipRect b)
{
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0 ||
	a.x + a.w <= b.x || b.x + b.w <= a.x ||
	a.y + a.h <= b.y || b.y + b.h <= a.y) {
	return true;
    }
    return false;
}

/*
 *----------------------------------------------------------------------
 *
 * intersectRectWithRect --
 *
 *	Replaces the first clipRect by its intersection with the second.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Modifies the clipRect referenced by the first argument.
 *
 *----------------------------------------------------------------------
 */

void intersectRectWithRect(
    clipRect *rectPtr,
    clipRect rect)
{
    float xmaxFirst = rectPtr->x + rectPtr->w;
    float ymaxFirst = rectPtr->y + rectPtr->h;
    float xmaxSecond = rect.x + rect.w;
    float ymaxSecond = rect.y + rect.h;
    rectPtr->x = fmaxf(rectPtr->x, rect.x);
    rectPtr->y = fmaxf(rectPtr->y, rect.y);
    rectPtr->w = fminf(xmaxFirst, xmaxSecond) - rectPtr->x;
    rectPtr->h = fminf(ymaxFirst, ymaxSecond) - rectPtr->y;
}

/*
 *----------------------------------------------------------------------
 *
 * addClipRect --
 *
 *	Adds a clipping rectangle for a subwindow to the buffer of the
 *	parent window.  Reallocates the buffer if needed.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	May reallocate the clipRectBuffer; updates clipRectCount.
 *
 *----------------------------------------------------------------------
 */

static inline void
addClipRect(
    TkWindow* subwinPtr,
    TkWindow* winPtr,
    float scale)
{
    TkWlWindowData *data = winPtr->privatePtr;

    /*
     * Allocate a larger buffer if necessary.
     */
    if (data->clipRectCount >= data->clipRectBufferSize - 1) {
	DEBUG_LOG("    Reallocating clipRects for %s", Tk_PathName(winPtr));
        data->clipRectBufferSize *= 2;
        data->clipRectBuffer = ckrealloc(data->clipRectBuffer,
	    data->clipRectBufferSize * sizeof(clipRect));
    }
    /*
     * The device flips the y coordinate if it needs to, so we should not
     * do that here.  We can use Tk coordinates with origin at the upper
     * left corner.
     */
    int n = data->clipRectCount;
    data->clipRectBuffer[data->clipRectCount++] = getBounds(subwinPtr, scale);
    DEBUG_LOG("    Adding clipRect for %s in %s: %.0fx%.0f+%.0f+%.0f",
	   Tk_PathName(subwinPtr), Tk_PathName(winPtr),
	   data->clipRectBuffer[n].w, data->clipRectBuffer[n].h,
	   data->clipRectBuffer[n].x, data->clipRectBuffer[n].y);
    /*
     * Record the container and the clipRect that will be used for the
     * subwindow when drawing the container in the private data of the
     * subwindow.
     */

    /*
     * Do not let a larger outer window overwrite a tighter container
     * already recorded for this subwindow.  For pack -in windows the
     * visual container is not the Tk parent.
     */
    {
        TkWindow *existing = TkWaylandGetContainer(subwinPtr);
        int keepExisting = 0;
        if (existing != NULL && existing != winPtr) {
            clipRect eb = getBounds(existing, scale);
            clipRect wb = getBounds(winPtr, scale);
            /* Existing container is inside (tighter than) this window. */
            if (eb.x >= wb.x && eb.y >= wb.y
                    && eb.x + eb.w <= wb.x + wb.w
                    && eb.y + eb.h <= wb.y + wb.h) {
                keepExisting = 1;
            }
        }
        if (!keepExisting) {
            subwinPtr->privatePtr->container = Tk_WindowId(winPtr);
            subwinPtr->privatePtr->containerRect = data->clipRectBuffer[n];
        }
    }
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandGetContainer --
 *
 *	The window whose clipping rectangles include winPtr, as recorded by
 *	addClipRect.  It is looked up by its ID: it need not be the parent
 *	of winPtr (pack -in), so it can be destroyed before winPtr.
 *
 * Results:
 *	The container, or NULL if there is none or it was destroyed.
 *
 *----------------------------------------------------------------------
 */

TkWindow *
TkWaylandGetContainer(
    TkWindow *winPtr)
{
    if (winPtr->privatePtr == NULL || winPtr->privatePtr->container == None) {
	return NULL;
    }
    return (TkWindow *)Tk_IdToWindow(winPtr->display,
	    winPtr->privatePtr->container);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandExposeOverlapping --
 *
 *	Queue an Expose for every mapped non-toplevel window in the subtree
 *	rooted at winPtr that overlaps the rectangle (rx, ry, rw, rh), which
 *	is given in toplevel coordinates.  (ox, oy) is winPtr's origin in the
 *	same coordinates.  The subtree rooted at skipPtr (a window that is
 *	going away) is ignored.  updateClipRects clips every child to its
 *	parent, so a subtree that misses the rectangle can be pruned.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Queues Expose events, each restricted to the overlapping part of the
 *	window.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWaylandExposeOverlapping(
    TkWindow *winPtr,
    int ox, int oy,
    TkWindow *skipPtr,
    int rx, int ry, int rw, int rh)
{
    TkWindow *childPtr;
    int x0, y0, x1, y1, wx1, wy1;

    if (winPtr == NULL || winPtr == skipPtr
	    || (winPtr->flags & TK_ALREADY_DEAD)) {
	return;
    }
    wx1 = ox + Tk_Width(winPtr);
    wy1 = oy + Tk_Height(winPtr);
    x0 = (rx > ox) ? rx : ox;
    y0 = (ry > oy) ? ry : oy;
    x1 = (rx + rw < wx1) ? rx + rw : wx1;
    y1 = (ry + rh < wy1) ? ry + rh : wy1;
    if (x0 >= x1 || y0 >= y1) {
	return;
    }
    if (Tk_IsTopLevel(winPtr) || Tk_IsMapped(winPtr)) {
	TkWaylandQueueExposeEvent(winPtr, x0 - ox, y0 - oy,
		x1 - x0, y1 - y0);
    }
    for (childPtr = winPtr->childList; childPtr != NULL;
	    childPtr = childPtr->nextPtr) {
	if (childPtr->parentPtr == winPtr && !Tk_IsTopLevel(childPtr)
		&& Tk_IsMapped(childPtr)) {
	    TkWaylandExposeOverlapping(childPtr,
		    ox + childPtr->changes.x, oy + childPtr->changes.y,
		    skipPtr, rx, ry, rw, rh);
	}
    }
}

/*
 *----------------------------------------------------------------------
 *
 * updateClipRects --
 *
 *	Rebuilds the list of clipping rectangles for a window based on the
 *	current geometry of its mapped children and higher siblings.  The
 *	rectangles are stored in the window's private data, with the four
 *	rectangles outside its bounds, as the clip mask.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Updates clipRectCount, clipRectBuffer, and maskRects.
 *
 *----------------------------------------------------------------------
 */

/*
 *----------------------------------------------------------------------
 *
 * updateClipRects --
 *
 *	Rebuilds the list of clipping rectangles for a window based on the
 *	current geometry of its mapped children and higher siblings.  The
 *	rectangles are stored in the window's private data, with the four
 *	rectangles outside its bounds, as the clip mask.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Updates clipRectCount, clipRectBuffer, and maskRects.
 *
 *----------------------------------------------------------------------
 */

void updateClipRects(
     TkWindow* winPtr,       /* The window to be updated. */
     TkWlWindow* wlWindow) /* The wlWindow for its toplevel. */
{
    DEBUG_LOG("    updateClipRects: %s", Tk_PathName(winPtr));
    float scale;
    TkWlGetWindowContentScale(wlWindow, &scale, NULL);
    int fbWidth, fbHeight;
    TkWlGetFramebufferSize(wlWindow, &fbWidth, &fbHeight);
    /* Reset the buffer. */
    winPtr->privatePtr->clipRectCount = 0;
    clipRect bounds = getBounds(winPtr, scale);
    clipRect effectiveBounds = bounds;

    /* Own extraRect (Tk_ClipDrawableToRect) */
    clipRect extraRect = winPtr->privatePtr->boundsRect;
    if (extraRect.w > 0 && extraRect.h > 0) {
        TkWindow *winPtr2 = winPtr;
        while (!Tk_IsTopLevel(winPtr2)) {
            extraRect.x += winPtr2->changes.x;
            extraRect.y += winPtr2->changes.y;
            winPtr2 = winPtr2->parentPtr;
        }
        extraRect.x *= scale;
        extraRect.y *= scale;
        extraRect.w *= scale;
        extraRect.h *= scale;
        extraRect = SnapClip(extraRect);
        intersectRectWithRect(&effectiveBounds, extraRect);
    }

    /*
     * If the window is a non-toplevel child, clip to the bounds of its
     * logical Tk parent.
     */
    if (!Tk_IsTopLevel(winPtr) && winPtr->parentPtr != NULL) {
        clipRect parentBounds = getBounds(winPtr->parentPtr, scale);
        intersectRectWithRect(&effectiveBounds, parentBounds);
    }

    /*
     * If the window is embedded (-container/-use), its visual container is
     * not its logical Tk parent -- an embedded window is itself a toplevel,
     * so the check above does not apply to it at all.  Tk_GetOtherWindow()
     * looks up the other half of a container/embedded pair when both
     * windows belong to this application, so use it to find the container
     * and clip to its bounds too.  (If the container lives in a different
     * application, Tk_GetOtherWindow() returns NULL and we have no way to
     * find its geometry, so no clipping against it is possible here.)
     */
    if (winPtr->flags & TK_EMBEDDED) {
        Tk_Window containerTkwin = Tk_GetOtherWindow((Tk_Window) winPtr);
        if (containerTkwin != NULL) {
            TkWindow *containerPtr = (TkWindow *) containerTkwin;
            clipRect containerBounds = getBounds(containerPtr, scale);
            DEBUG_LOG("    updateClipRects: %s is embedded, clipping to container %s",
                Tk_PathName(winPtr), Tk_PathName(containerPtr));
            intersectRectWithRect(&effectiveBounds, containerBounds);
        }
    }
    bounds = effectiveBounds;
    DEBUG_LOG("effectiveBounds for %s: %.0fx%.0f+%.0f+%.0f (fb %dx%d)",
        Tk_PathName(winPtr), bounds.w, bounds.h, bounds.x, bounds.y, fbWidth, fbHeight);
    if (bounds.w <= 0 || bounds.h <= 0) {
        DEBUG_LOG("COLLAPSED effectiveBounds for %s: %.0fx%.0f+%.0f+%.0f - using full bounds fallback",
            Tk_PathName(winPtr), effectiveBounds.w, effectiveBounds.h, effectiveBounds.x, effectiveBounds.y);
        bounds = getBounds(winPtr, scale);
    }
    /* Add clipRects for children that overlap the window. */
    for (TkWindow *childPtr = winPtr->childList;
	 childPtr != NULL;
	 childPtr = childPtr->nextPtr) {
	if (!Tk_IsMapped(childPtr)) {
	     DEBUG_LOG("    UpdateClipRects: Not clipping unmapped child %s",
		 Tk_PathName(childPtr));
	     continue;
	    }
	if (!disjoint(bounds, getBounds(childPtr, scale))) {
	    addClipRect(childPtr, winPtr, scale);
	} else {
	     DEBUG_LOG("    UpdateClipRects: Not clipping disjoint child %s",
		 Tk_PathName(childPtr));
	}
    }
    /*
     * Pack -in windows: a window can be visually inside this window
     * without being a Tk child of it. The children loop
     * above therefore never clips this window around it, so this
     * window's background can paint over it.  Scan the whole
     * toplevel subtree for mapped windows whose bounds are contained
     * in this window's bounds and which are not already Tk children
     * of it, and clip around them too.  Containment (not mere
     * overlap) is required so unrelated overlapping windows are not
     * clipped here; those are handled by the sibling loop below.
     */
    {
        TkWindow *topPtr = winPtr;
        while (topPtr != NULL && !Tk_IsTopLevel(topPtr)) {
            topPtr = topPtr->parentPtr;
        }
        if (topPtr != NULL) {
            /* Walk the toplevel subtree iteratively via recursion helper:
             * reuse childList traversal with an explicit stack-free
             * depth-first walk implemented as a nested function is not
             * possible in C89, so do a simple recursive scan by
             * calling a local lambda-equivalent: fall through to the
             * helper below via a static forward declaration is
             * avoided by inlining the walk with a small manual stack. */
            TkWindow *stack[256];
            int sp = 0;
            stack[sp++] = topPtr;
            while (sp > 0) {
                TkWindow *cur = stack[--sp];
                TkWindow *ch;
                for (ch = cur->childList; ch != NULL; ch = ch->nextPtr) {
                    if (sp < 256) stack[sp++] = ch;
                }
                if (cur == winPtr || cur == topPtr) continue;
                if (cur->parentPtr == winPtr) continue; /* already handled */
                /*
                 * Never clip an ancestor out of its descendant.  A child
                 * that exactly fills its parent (a scrollbar in a frame
                 * of the same size, a label in a status-bar frame) has
                 * bounds "contained" in the ancestor's bounds, and the
                 * containment test below is not strict, so without this
                 * the ancestor is masked out of the child's whole area
                 * and the child can never draw anything.
                 */
                {
                    TkWindow *anc;
                    int isAncestor = 0;

                    for (anc = winPtr->parentPtr; anc != NULL;
                            anc = anc->parentPtr) {
                        if (anc == cur) {
                            isAncestor = 1;
                            break;
                        }
                    }
                    if (isAncestor) continue;
                }
                if (!Tk_IsMapped(cur) || Tk_IsTopLevel(cur)) continue;
                {
                    clipRect cb = getBounds(cur, scale);
                    if (cb.x >= bounds.x && cb.y >= bounds.y
                            && cb.x + cb.w <= bounds.x + bounds.w
                            && cb.y + cb.h <= bounds.y + bounds.h
                            && !disjoint(bounds, cb)) {
                        addClipRect(cur, winPtr, scale);
                    }
                }
            }
        }
    }
    /* Add clipRects for non-toplevel siblings higher in the stacking order
     * that overlap the window . */
    if (!Tk_IsTopLevel(winPtr)) {
        for (TkWindow *sibPtr = winPtr->nextPtr;
	     sibPtr != NULL;
	     sibPtr = sibPtr->nextPtr) {
	    if (!Tk_IsTopLevel(sibPtr) &&
		Tk_IsMapped(sibPtr) &&
		!disjoint(bounds, getBounds(sibPtr, scale))) {
	        addClipRect(sibPtr, winPtr, scale);
	    }
	}
    }

    /*
     * The clip mask is the clipRects and 4 rectangles for clipping all
     * drawing to the window bounds.
     */

    TkWlWindowData *data = winPtr->privatePtr;
    int n = 0;

    if (data->maskRects) {
	ckfree(data->maskRects);
    }
    data->maskRects = (TkWlRect *) ckalloc(
	    (data->clipRectCount + 4) * sizeof(TkWlRect));

    /*
     * Add all of the clipRects in the clipRect buffer to the mask.
     */

    clipRect *clipRects = data->clipRectBuffer;
    for (int i = 0; i < data->clipRectCount; i++) {
	data->maskRects[n++] = (TkWlRect) {
	    clipRects[i].x, clipRects[i].y, clipRects[i].w, clipRects[i].h};
    }

    /* Generate 4 additional clipRects to clip all drawing to the bounds
     * rectangle, which has been intersected with the extra rectangle added by
     * TkClipDrawableToRect, if there was one.
     *
     *   (0,0) o ------------------------o
     *         |           top           |
     *         o--------o--------o-------o
     *         | left   | bounds | right |
     *         o--------o--------o-------o
     *         |          bottom         |
     *         o-------------------------o (fbWidth, fbHeight)
     *
     */
    clipRect top = (clipRect) {
	.x = 0, .y = 0, .w = fbWidth, .h = bounds.y};
    clipRect left = (clipRect) {
	.x = 0, .y = bounds.y, .w = bounds.x, .h = bounds.h};
    clipRect right = (clipRect) {
	.x = bounds.x + bounds.w, .y = bounds.y,
	.w = fbWidth - bounds.x - bounds.w, .h = bounds.h};
    clipRect bottom = (clipRect) {
	.x = 0, .y = bounds.y + bounds.h,
	.w = fbWidth, .h = fbHeight - bounds.y - bounds.h};
    /* Add these 4 clipRects to the mask. */
    data->maskRects[n++] = (TkWlRect) {top.x, top.y, top.w, top.h};
    data->maskRects[n++] = (TkWlRect) {left.x, left.y, left.w, left.h};
    data->maskRects[n++] = (TkWlRect) {right.x, right.y, right.w, right.h};
    data->maskRects[n++] = (TkWlRect) {bottom.x, bottom.y, bottom.w, bottom.h};
    data->maskRectCount = n;
}

/*
 *----------------------------------------------------------------------
 *
 * tkWaylandDrawClipMask --
 *
 *	Gives the clipping mask of the given window to the device of the
 *	renderer of its toplevel, for the next frame in the backing store.
 *	The device keeps the drawing out of the rectangles of the mask.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	The GL device draws the mask into the depth buffer of the backing
 *	store and turns on the depth test.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE
void tkWaylandDrawClipMask(
    TkWindow* winPtr,
    TkWlWindow* wlWindow)
{
    if (winPtr->privatePtr && winPtr->privatePtr->clipDirty) {
        updateClipRects(winPtr, wlWindow);
        winPtr->privatePtr->clipDirty = 0;
    }
    DEBUG_LOG("Drawing ClipMask for %s with %d clipRects",
	   Tk_PathName(winPtr), winPtr->privatePtr->maskRectCount);
    TkWlInfo *infoPtr = TkWlGetWindowUserPointer(wlWindow);
    TkWlTarget *target = infoPtr->winPtr->privatePtr->target;
    TkWlRClipMask(infoPtr->r, target, winPtr->privatePtr->maskRects,
	    winPtr->privatePtr->maskRectCount);
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
