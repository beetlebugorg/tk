/*
 * tkWaylandButton.c --
 *
 *      This file implements the Wayland specific portion of the button widgets.
 *
 *  Copyright © 1996-1997 Sun Microsystems, Inc.
 *  Copyright © 2026 Kevin Walzer
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

/* Debugging
#define DEBUG_CHANNEL stdout
#define DEBUG_LABEL "button"
*/

#include "tkInt.h"
#include "tkButton.h"
#include "default.h"
#include "tk3d.h"
#include "tkWaylandInt.h"
#include <X11/Xlib.h>

/*
 * Shared with menu widget.
 */
extern void TkpDrawCheckIndicator(Tk_Window tkwin,
    Display *display, Drawable d, int x, int y,
    Tk_3DBorder bgBorder, XColor *indicatorColor,
    XColor *selectColor, XColor *disColor, int indicatorSize,
    int on, int disabled, int mode);

void ImageChanged(			/* to be passed to Tk_GetImage() */
    void *clientData,
    int x, int y, int width, int height,
    int imageWidth, int imageHeight);

static void TkpButtonWorldChanged(void *instanceData);

/*
 * Class function table.
 */
const Tk_ClassProcs tkpButtonProcs = {
    sizeof(Tk_ClassProcs),
    TkpButtonWorldChanged,
    NULL,
    NULL
};

/*
 * Indicator draw modes.
 */
#define CHECK_BUTTON  0
#define CHECK_MENU    1
#define RADIO_BUTTON  2
#define RADIO_MENU    3

/*
 * Indicator sizes (base values — later scaled).
 */
#define CHECK_BUTTON_DIM 16
#define CHECK_MENU_DIM    8
#define RADIO_BUTTON_DIM 16
#define RADIO_MENU_DIM    8

/*
 * -------------------------------------------------------------------------
 * ImageChanged --
 *
 *      Callback for Tk_GetImage changes.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      None.
 * ------------------------------------------------------------------------
 */

void
ImageChanged(TCL_UNUSED(void *),
             TCL_UNUSED(int), /* x */
             TCL_UNUSED(int), /* y */
             TCL_UNUSED(int), /* width */
             TCL_UNUSED(int), /* height */
             TCL_UNUSED(int), /*imageWidth*/
             TCL_UNUSED(int)) /*imageHeight */
{

  DEBUG_LOG("ImageChanged");
  /* No-op. */

}

/*
 * -------------------------------------------------------------------------
 * TkpCreateButton --
 *
 *      Create Wayland-specific button structure.
 *      For Wayland, we just use the base TkButton structure.
 *
 * Results:
 *      Returns pointer to newly allocated TkButton.
 *
 * Side effects:
 *      Allocates memory.
 * ------------------------------------------------------------------------
*/

TkButton *
TkpCreateButton(
    TCL_UNUSED(Tk_Window))
{
    TkButton* ButtonPtr = Tcl_Alloc(sizeof(TkButton));
    return ButtonPtr;
}


/*
 * -------------------------------------------------------------------------
 * ShiftByOffset --
 *
 *      Apply visual offset for non-strict Motif buttons.
 *
 * Results:
 *      Modifies x and y coordinates.
 *
 * Side effects:
 *      None.
 * ------------------------------------------------------------------------
*/

static void
ShiftByOffset(
    TkButton *butPtr,
    int relief,
    int *x,
    int *y,
    int width,
    int height)
{
    DEBUG_LOG("ShiftByOffset: %s", Tk_PathName(butPtr->tkwin));
    if (relief != TK_RELIEF_RAISED && butPtr->type == TYPE_BUTTON &&
        !Tk_StrictMotif(butPtr->tkwin)) {
        int shiftX = (relief == TK_RELIEF_SUNKEN) ? 2 : 1;
        int shiftY = shiftX;

        if (relief != TK_RELIEF_RIDGE) {
            if ((Tk_Width(butPtr->tkwin) - width) % 2 == 0)  shiftX--;
            if ((Tk_Height(butPtr->tkwin) - height) % 2 == 0) shiftY--;
        }
        *x += shiftX;
        *y += shiftY;
    }
}

/*
 * -------------------------------------------------------------------------
 * DrawButtonBitmap --
 *
 *      Draw a Tk bitmap using NanoVG. Converts the 1‑bit bitmap to an
 *      RGBA image using the GC’s foreground color and draws it.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Draws bitmap at specified location.
 * ------------------------------------------------------------------------
*/

static void
DrawButtonBitmap(
    TkButton *butPtr,
    int x,
    int y,
    int width,
    int height)
{
    Drawable d = TkWaylandDrawableForTkWindow((TkWindow*) butPtr->tkwin);
    GC currentGC;
    if (!butPtr->bitmap) {
        DEBUG_LOG("DrawButtonBitmap: no bitmap for %s", Tk_PathName(butPtr));
        goto fallback_rect;
    }
    /* Get the appropriate graphics context for the button state. */
    if (butPtr->state == STATE_DISABLED && butPtr->disabledFg) {
        currentGC = butPtr->disabledGC;
    } else if (butPtr->state == STATE_ACTIVE && !Tk_StrictMotif(butPtr->tkwin)) {
        currentGC = butPtr->activeTextGC;
    } else {
      currentGC = butPtr->normalTextGC;
    }
    if (currentGC) {
        XCopyPlane(butPtr->display, butPtr->bitmap, d, currentGC, 0, 0,
		   width, height, x, y, 1);
	return;
    } else {
        DEBUG_LOG("No graphics context for drawing bitmap");
	goto fallback_rect;
    }

fallback_rect:
    TkWlRenderer *rd = TkWaylandGetRenderer(d);
    TkWlRBeginPath(rd);
    TkWlRRect(rd, x, y, width, height);
    TkWlRFillColor(rd, TkWlRGBA(192, 192, 192, 255));
    TkWlRFill(rd);
    return;
}

/*
 * -------------------------------------------------------------------------
 * DrawButtonImage --
 *
 *      Helper function to draw an image or bitmap using NanoVG.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Draws image at specified location.
 * ------------------------------------------------------------------------
*/

static void
DrawButtonImage(
    TkButton *butPtr,
    int x,
    int y,
    int width,
    int height,
    int selected)
{
    if (butPtr->image) {
        Drawable drawable = TkWaylandDrawableForTkWindow((TkWindow *) butPtr->tkwin);
        if (selected && butPtr->selectImage) {
            Tk_RedrawImage(butPtr->selectImage, 0, 0, width, height,
                           drawable, x, y);
        } else if ((butPtr->flags & TRISTATED) && butPtr->tristateImage) {
            Tk_RedrawImage(butPtr->tristateImage, 0, 0, width, height,
                           drawable, x, y);
        } else {
            Tk_RedrawImage(butPtr->image, 0, 0, width, height,
                           drawable, x, y);
        }
    } else if (butPtr->bitmap != None) {
        /* Bitmap drawing – convert to RGBA and draw with NanoVG. */
        DrawButtonBitmap(butPtr, x, y, width, height);
    }
}

/*
 * -------------------------------------------------------------------------
 * DrawButtonText --
 *
 *      Helper function to draw text layout using NanoVG.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Draws text at specified location.
 * ------------------------------------------------------------------------
*/

static void
DrawButtonText(
    TkButton *butPtr,
    int x,
    int y,
    GC textGC,		/* The GC of the text, or NULL for the GC of the
			 * state of the button. */
    Tk_Font boldFont)	/* A bold font for the text, or NULL. */
{
    GC currentGC;
    Drawable drawable = TkWaylandDrawableForTkWindow((TkWindow *) butPtr->tkwin);

    /* Select appropriate GC based on button state. */
    if (textGC != NULL) {
	currentGC = textGC;
    } else if (butPtr->state == STATE_DISABLED && butPtr->disabledFg) {
        currentGC = butPtr->disabledGC;
    } else if (butPtr->state == STATE_ACTIVE &&
	       !Tk_StrictMotif(butPtr->tkwin)) {
        currentGC = butPtr->activeTextGC;
    } else {
        currentGC = butPtr->normalTextGC;
    }

    if (butPtr->type == TYPE_LABEL && butPtr->angle != 0.0) {
	TkDrawAngledTextLayout(butPtr->display, drawable, currentGC,
		butPtr->textLayout, x + butPtr->xoffset,
		y + butPtr->yoffset, butPtr->angle, 0, -1);
	TkUnderlineAngledTextLayout(butPtr->display, drawable, currentGC,
		butPtr->textLayout, x + butPtr->xoffset,
		y + butPtr->yoffset, butPtr->angle, butPtr->underline);
	return;
    }

    if (boldFont != NULL) {
	int bw, bh, wrapLength;
	Tk_TextLayout layout;

	Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->wrapLengthObj,
		&wrapLength);
	layout = Tk_ComputeTextLayout(boldFont,
		Tcl_GetString(butPtr->textPtr), TCL_INDEX_NONE, wrapLength,
		butPtr->justify, 0, &bw, &bh);

	/* The bold text has the same center as the usual text. */
	x += (butPtr->textWidth - bw) / 2;
	y += (butPtr->textHeight - bh) / 2;
	Tk_DrawTextLayout(butPtr->display, drawable, currentGC, layout,
		x, y, 0, -1);
	Tk_UnderlineTextLayout(butPtr->display, drawable, currentGC, layout,
		x, y, butPtr->underline);
	Tk_FreeTextLayout(layout);
	return;
    }

    /* Draw the text layout. */
    Tk_DrawTextLayout(butPtr->display, drawable, currentGC,
		      butPtr->textLayout, x, y, 0, -1);

    /* Draw underline if needed. */
    Tk_UnderlineTextLayout(butPtr->display, drawable, currentGC,
			   butPtr->textLayout, x, y, butPtr->underline);
}

/*
 * -------------------------------------------------------------------------
 * AccentTextGC --
 *
 *      A GC for text in the color of the option accentForeground, for a
 *      label on an accent fill.
 *
 * Results:
 *      The GC, that the caller frees, or NULL when the option is not set.
 *
 * Side effects:
 *      None.
 *
 * -------------------------------------------------------------------------
 */

static GC
AccentTextGC(
    TkButton *butPtr)
{
    Tk_Window tkwin = butPtr->tkwin;
    const char *fg = Tk_GetOption(tkwin, "accentForeground",
	    "AccentForeground");
    XColor *color = fg ? Tk_GetColor(NULL, tkwin, fg) : NULL;
    XGCValues gcValues;
    GC gc;

    if (color == NULL) {
	return NULL;
    }
    gcValues.foreground = color->pixel;
    gcValues.background = Tk_3DBorderColor(butPtr->normalBorder)->pixel;
    gcValues.font = Tk_FontId(butPtr->tkfont);
    gcValues.graphics_exposures = False;
    gc = Tk_GetGC(tkwin,
	    GCForeground | GCBackground | GCFont | GCGraphicsExposures,
	    &gcValues);
    Tk_FreeColor(color);
    return gc;
}

/*
 * -------------------------------------------------------------------------
 * ButtonModern --
 *
 *      Tells if a button, a check button, or a radio button draws the
 *      modern look: the option database asks for it, and the script did
 *      not set -relief, -borderwidth, or -background (or -offrelief, for a
 *      check or radio button with no indicator).  A push button is
 *      sunken while the pointer presses it: that is the pressed look, and
 *      *pressedPtr is set.  A label draws the classic way.
 *
 * -------------------------------------------------------------------------
 */

static int
ButtonModern(
    TkButton *butPtr,
    int *pressedPtr)
{
    Tk_Window tkwin = butPtr->tkwin;
    const char *relief = Tk_NameOfRelief(butPtr->relief);
    const char *dRelief = (butPtr->type == TYPE_BUTTON)
	    ? DEF_BUTTON_RELIEF : DEF_LABCHKRAD_RELIEF;

    *pressedPtr = 0;
    if (butPtr->type == TYPE_LABEL || !TkWlModernLook(tkwin)) {
	return 0;
    }
    if (butPtr->type != TYPE_BUTTON && !butPtr->indicatorOn
	    && !TkWlModernIsDefault(tkwin, Tk_NameOfRelief(butPtr->offRelief),
		    "offRelief", "OffRelief", DEF_BUTTON_RELIEF)) {
	return 0;
    }
    if (butPtr->type == TYPE_BUTTON && butPtr->relief == TK_RELIEF_SUNKEN) {
	const char *w = Tcl_GetVar2(butPtr->interp, "::tk::Priv",
		"buttonWindow", TCL_GLOBAL_ONLY);
	const char *was = Tcl_GetVar2(butPtr->interp, "::tk::Priv",
		"relief", TCL_GLOBAL_ONLY);

	if (w == NULL || strcmp(w, Tk_PathName(tkwin)) != 0
		|| was == NULL) {
	    return 0;
	}
	relief = was;
	*pressedPtr = 1;
    }
    return TkWlModernIsDefault(tkwin, relief, "relief", "Relief", dRelief)
	    && TkWlModernIsDefault(tkwin,
		    Tcl_GetString(butPtr->borderWidthObj), "borderWidth",
		    "BorderWidth", DEF_BUTTON_BORDER_WIDTH)
	    && TkWlModernIsDefault(tkwin,
		    Tk_NameOf3DBorder(butPtr->normalBorder), "background",
		    "Background", NULL);
}

/*
 * -------------------------------------------------------------------------
 * SegmentNeighbor --
 *
 *      Finds the sibling of a check or radio button with no indicator that
 *      is a segment of the same control: a mapped button of the same class,
 *      also with no indicator, that touches the button on the left (SIDE
 *      < 0) or on the right (SIDE > 0), with the same top and height.
 *
 * Results:
 *      The button of the neighbor, or NULL.
 *
 * Side effects:
 *      None.
 *
 * -------------------------------------------------------------------------
 */

#define SEGMENT_PAD_X	12	/* The space between the edge of the group
				 * and the text, at each side. */
#define SEGMENT_PAD_Y	6	/* The same space above and below. */
#define SEGMENT_REACH	12	/* How far the box of a segment reaches past
				 * a side with a neighbor. */
#define SEGMENT_RADIUS	6.0f	/* The radius of the round ends. */
#define SEGMENT_INSET	2	/* The space for the focus ring. */
#define DIVIDER_MARGIN	6	/* The space above and below a divider. */

static TkButton *
SegmentNeighbor(
    TkButton *butPtr,
    int side)
{
    TkWindow *winPtr = (TkWindow *) butPtr->tkwin;
    TkWindow *sib;

    if (winPtr->parentPtr == NULL) {
	return NULL;
    }
    for (sib = winPtr->parentPtr->childList; sib != NULL;
	    sib = sib->nextPtr) {
	TkButton *other;

	if (sib == winPtr || !Tk_IsMapped(sib)
		|| sib->classProcsPtr != winPtr->classProcsPtr
		|| sib->instanceData == NULL
		|| sib->changes.y != winPtr->changes.y
		|| sib->changes.height != winPtr->changes.height) {
	    continue;
	}
	other = (TkButton *) sib->instanceData;
	if (other->type != butPtr->type || other->indicatorOn) {
	    continue;
	}
	if (side < 0 && sib->changes.x + sib->changes.width
		== winPtr->changes.x) {
	    return other;
	}
	if (side > 0 && sib->changes.x
		== winPtr->changes.x + winPtr->changes.width) {
	    return other;
	}
    }
    return NULL;
}

/*
 * -------------------------------------------------------------------------
 * SegmentSelected --
 *
 *      Tells if the segment on the left (SIDE < 0) or on the right of a
 *      button is selected.
 *
 * Results:
 *      1 when that neighbor (see SegmentNeighbor) is selected, else 0.
 *
 * Side effects:
 *      None.
 *
 * -------------------------------------------------------------------------
 */

static int
SegmentSelected(
    TkButton *butPtr,
    int side)
{
    TkButton *other = SegmentNeighbor(butPtr, side);

    return other != NULL && (other->flags & SELECTED) != 0;
}

/*
 * -------------------------------------------------------------------------
 * SegmentGroupFocus --
 *
 *      Tells if a segment of the group of a button has the focus.  The
 *      group is the row of segments that touch (see SegmentNeighbor).
 *
 * Results:
 *      1 when the button or a segment of its group has the focus, else 0.
 *
 * Side effects:
 *      None.
 *
 * -------------------------------------------------------------------------
 */

static int
SegmentGroupFocus(
    TkButton *butPtr)
{
    int side;

    if (butPtr->flags & GOT_FOCUS) {
	return 1;
    }
    for (side = -1; side <= 1; side += 2) {
	TkButton *other = SegmentNeighbor(butPtr, side);
	int n = 0;

	/* The limit stops the walk in a ring of windows. */
	while (other != NULL && n++ < 64) {
	    if (other->flags & GOT_FOCUS) {
		return 1;
	    }
	    other = SegmentNeighbor(other, side);
	}
    }
    return 0;
}

/*
 * -------------------------------------------------------------------------
 * SegmentExtraPad --
 *
 *      The space that a segment adds to -padx and -pady, so that its text
 *      is SEGMENT_PAD_X and SEGMENT_PAD_Y inside the edge of the group.  A
 *      larger -padx or -pady of the script wins: then nothing is added.
 *
 * Results:
 *      The space at each side in *extraXPtr and *extraYPtr.
 *
 * Side effects:
 *      None.
 *
 * -------------------------------------------------------------------------
 */

static void
SegmentExtraPad(
    TkButton *butPtr,
    int padX, int padY,
    int *extraXPtr, int *extraYPtr)
{
    int x = SEGMENT_PAD_X + SEGMENT_INSET - butPtr->inset - padX;
    int y = SEGMENT_PAD_Y + SEGMENT_INSET - butPtr->inset - padY;

    *extraXPtr = x > 0 ? x : 0;
    *extraYPtr = y > 0 ? y : 0;
}

/*
 * -------------------------------------------------------------------------
 * DrawModernSegment --
 *
 *      Draws a check or radio button with no indicator as a segment of a
 *      segmented control.  Buttons of this kind that touch in a row make
 *      one round group with a light edge: each one draws its part of the
 *      group, and the box reaches past the sides that have a neighbor, so
 *      that only the two ends are round.  The selected segment has a fill
 *      in the accent color, SELECT_INSET pixels inside the edge of the
 *      group and of the segment, with corners that follow the corners of
 *      the group.  The hover color shows the same way under the pointer.
 *      A thin line divides two segments when neither one is selected.  When
 *      a segment of the group has the focus, the focus ring goes round the
 *      whole group: each segment draws its part, as with the edge.  The
 *      selected segment has no ring of its own.  In the high contrast set
 *      the label of the selected segment is bold.
 *
 * Results:
 *      A GC for the text of a selected segment (in accentForeground), that
 *      the caller frees, or NULL for the usual GC.  *boldPtr gets the bold
 *      font of the label in the high contrast set, that the caller frees
 *      with Tk_FreeFont, or NULL.
 *
 * Side effects:
 *      Draws into the drawable.
 *
 * -------------------------------------------------------------------------
 */

#define SEGMENT_SHOWN_SELECTED (1 << 8)
				/* A flag of a segment: the last draw showed
				 * it selected. */
#define SEGMENT_SHOWN_RING (1 << 9)
				/* A flag of a segment: the last draw showed
				 * the focus ring of the group. */
#define SELECT_INSET	2	/* The space between the edge of the group
				 * and the fill of the selected segment. */

static GC
DrawModernSegment(
    TkButton *butPtr,
    Drawable drawable,
    Tk_Font *boldPtr)
{
    Tk_Window tkwin = butPtr->tkwin;
    int w = Tk_Width(tkwin), h = Tk_Height(tkwin);
    int left = SegmentNeighbor(butPtr, -1) != NULL;
    int right = SegmentNeighbor(butPtr, 1) != NULL;
    int selected = (butPtr->flags & SELECTED) != 0;
    int hover = butPtr->state == STATE_ACTIVE && !selected;
    int bx = left ? -SEGMENT_REACH : 0;
    int bw = w + (left ? SEGMENT_REACH : 0) + (right ? SEGMENT_REACH : 0);
    int sx0 = (left ? 0 : SEGMENT_INSET) + SELECT_INSET;
    int sx1 = (right ? w : w - SEGMENT_INSET) - SELECT_INSET;
    int sy = SEGMENT_INSET + SELECT_INSET;
    TkWlColor fill, edge, ring, accent, hot;
    int hasEdge, hasRing = 0, hasAccent, hasHot = 0;
    int groupFocus = SegmentGroupFocus(butPtr);
    GC gc = NULL;

    /*
     * The divider between two segments depends on the state of both, but
     * Tk redraws only the button whose state changed: redraw the
     * neighbors when the state of this one changes.
     */
    if (!selected != !(butPtr->flags & SEGMENT_SHOWN_SELECTED)
	    || !groupFocus != !(butPtr->flags & SEGMENT_SHOWN_RING)) {
	int side;

	if (!selected != !(butPtr->flags & SEGMENT_SHOWN_SELECTED)) {
	    butPtr->flags ^= SEGMENT_SHOWN_SELECTED;
	}
	if (!groupFocus != !(butPtr->flags & SEGMENT_SHOWN_RING)) {
	    butPtr->flags ^= SEGMENT_SHOWN_RING;
	}
	for (side = -1; side <= 1; side += 2) {
	    TkButton *other = SegmentNeighbor(butPtr, side);

	    if (other != NULL && !(other->flags & REDRAW_PENDING)) {
		other->flags |= REDRAW_PENDING;
		Tcl_DoWhenIdle(TkpDisplayButton, other);
	    }
	}
    }
    *boldPtr = NULL;
    if (!TkWlModernColor(tkwin, "fieldColor", "FieldColor", &fill)) {
	fill = TkWaylandXColorToColor(Tk_3DBorderColor(butPtr->normalBorder));
    }
    if (hover) {
	hasHot = TkWlModernColor(tkwin, "hoverColor", "HoverColor", &hot);
    }
    hasEdge = TkWlModernColor(tkwin, "borderColor", "BorderColor", &edge);
    hasAccent = TkWlModernColor(tkwin, "accentColor", "AccentColor",
	    &accent);
    if (groupFocus) {
	hasRing = TkWlModernColor(tkwin, "ringColor", "RingColor", &ring);
    }
    TkWlModernBox(tkwin, drawable, bx, 0, bw, h, SEGMENT_INSET,
	    SEGMENT_RADIUS, 1, &fill, hasEdge ? &edge : NULL, NULL);
    if ((selected && hasAccent) || hasHot) {
	TkWlModernFill(drawable, (float) sx0, (float) sy,
		(float) (sx1 - sx0), (float) (h - 2 * sy),
		SEGMENT_RADIUS - SELECT_INSET, selected ? &accent : &hot, NULL);
    }
    if (left && hasEdge && !selected && !SegmentSelected(butPtr, -1)) {
	/* The line between this segment and the one on the left. */
	TkWlModernFill(drawable, 0, DIVIDER_MARGIN, 1, h - 2 * DIVIDER_MARGIN,
		0, &edge, NULL);
    }
    if (hasRing) {
	TkWlModernBox(tkwin, drawable, bx, 0, bw, h, SEGMENT_INSET,
		SEGMENT_RADIUS, 0, NULL, NULL, &ring);
    }
    if (selected && TkWlModernHighContrast(tkwin)) {
	TkFont *fontPtr = (TkFont *) butPtr->tkfont;
	Tcl_Obj *objv[3], *descObj;

	objv[0] = Tcl_NewStringObj(fontPtr->fa.family, -1);
	objv[1] = Tcl_NewDoubleObj(fontPtr->fa.size);
	objv[2] = Tcl_NewStringObj("bold", -1);
	descObj = Tcl_NewListObj(3, objv);
	Tcl_IncrRefCount(descObj);
	*boldPtr = Tk_AllocFontFromObj(NULL, tkwin, descObj);
	Tcl_DecrRefCount(descObj);
    }
    if (selected && hasAccent && butPtr->state != STATE_DISABLED) {
	gc = AccentTextGC(butPtr);
    }
    return gc;
}

/*
 * -------------------------------------------------------------------------
 * DrawModernIndicator --
 *
 *      Draws the indicator of a check or radio button with the modern
 *      look: a round box or a circle in the field color with an edge, in
 *      the accent color with a white mark when selected, and a focus ring
 *      when the button has the focus.
 *
 * -------------------------------------------------------------------------
 */

static void
DrawModernIndicator(
    TkButton *butPtr,
    Drawable d,
    int x, int y, int size)
{
    Tk_Window tkwin = butPtr->tkwin;
    int radio = (butPtr->type == TYPE_RADIO_BUTTON);
    int on = (butPtr->flags & SELECTED) != 0;
    int tri = (butPtr->flags & TRISTATED) != 0;
    float r = radio ? -1.0f : 4.0f;
    TkWlColor fill, edge, mark, ring;
    int hasFill, hasEdge;

    if (on || tri) {
	hasFill = TkWlModernColor(tkwin, "accentColor", "AccentColor", &fill);
	edge = fill;
	hasEdge = hasFill;
    } else {
	hasFill = TkWlModernColor(tkwin, "fieldColor", "FieldColor", &fill);
	hasEdge = TkWlModernColor(tkwin,
		butPtr->state == STATE_ACTIVE
			? "accentColor" : "controlBorderColor",
		butPtr->state == STATE_ACTIVE
			? "AccentColor" : "ControlBorderColor",
		&edge);
    }
    if (butPtr->state == STATE_DISABLED) {
	fill.a *= 0.5f;
	edge.a *= 0.5f;
    }
    TkWlModernFill(d, (float) x, (float) y, (float) size, (float) size, r,
	    hasFill ? &fill : NULL, hasEdge ? &edge : NULL);
    if ((on || tri) && TkWlModernColor(tkwin, "accentForeground",
	    "AccentForeground", &mark)) {
	if (radio && on) {
	    float dot = size * 0.4f;

	    TkWlModernFill(d, x + (size - dot) / 2, y + (size - dot) / 2,
		    dot, dot, -1.0f, &mark, NULL);
	} else {
	    TkWlModernMark(d, (float) x, (float) y, (float) size,
		    tri ? 1 : 0, mark);
	}
    }
    if ((butPtr->flags & GOT_FOCUS)
	    && TkWlModernColor(tkwin, "ringColor", "RingColor", &ring)) {
	TkWaylandDrawingContext dc;

	if (TkWaylandBeginDraw(d, NULL, &dc) == TCL_OK) {
	    TkWlRBeginPath(dc.r);
	    if (radio) {
		TkWlRCircle(dc.r, x + size / 2.0f, y + size / 2.0f,
			size / 2.0f + 2.0f);
	    } else {
		TkWlRRoundedRect(dc.r, x - 2.0f, y - 2.0f, size + 4.0f,
			size + 4.0f, 6.0f);
	    }
	    TkWlRStrokeWidth(dc.r, 2.0f);
	    TkWlRStrokeColor(dc.r, ring);
	    TkWlRStroke(dc.r);
	    TkWaylandEndDraw(&dc);
	}
    }
}

/*
 * -------------------------------------------------------------------------
 * TkpDisplayButton --
 *
 *      Main drawing routine for Wayland buttons and labels using NanoVG.
 *
 * Results:
 *      Button is drawn to window.
 *
 * Side effects:
 *      Draws to window surface.
 * ------------------------------------------------------------------------
 */

void
TkpDisplayButton(void *clientData)
{
    TkButton *butPtr = clientData;
    Tk_Window tkwin = butPtr->tkwin;
    butPtr->flags &= ~REDRAW_PENDING;
    if (!tkwin || !Tk_IsMapped(tkwin)) {
        return;
    }
    TkWaylandDrawingContext dc;
    GC currentGC = butPtr->activeTextGC;
    int x = 0, y = 0, relief;
    int width = 0, height = 0;
    int fullWidth = 0, fullHeight = 0;
    int textXOffset = 0, textYOffset = 0;
    int haveImage = 0, haveText = 0;
    int imageXOffset = 0, imageYOffset = 0;
    int padX, padY, bd, hl;
    int winWidth, winHeight;
    int modern, pressed;
    GC segTextGC = NULL;
    Tk_Font segFont = NULL;
    Drawable drawable = TkWaylandDrawableForTkWindow((TkWindow *)tkwin);
    winWidth = Tk_Width(tkwin);
    winHeight = Tk_Height(tkwin);
    relief = butPtr->relief;
    /* Check buttons without an indicator show their state by the relief. */
    if (butPtr->type >= TYPE_CHECK_BUTTON && !butPtr->indicatorOn) {
      if (butPtr->flags & SELECTED) {
            relief = TK_RELIEF_SUNKEN;
        } else if (butPtr->overRelief != relief) {
            relief = butPtr->offRelief;
        }
    }

    /* Get padding and  border and highlight widths. */
    Tk_GetPixelsFromObj(NULL, tkwin, butPtr->padXObj, &padX);
    Tk_GetPixelsFromObj(NULL, tkwin, butPtr->padYObj, &padY);
    Tk_GetPixelsFromObj(NULL, tkwin, butPtr->borderWidthObj, &bd);
    Tk_GetPixelsFromObj(NULL, tkwin, butPtr->highlightWidthObj, &hl);

    /* Background fill - using 3D border drawing. */
    Tk_Fill3DRectangle(tkwin, drawable, butPtr->normalBorder, 0, 0,
		       winWidth, winHeight, 0, TK_RELIEF_FLAT);
    modern = ButtonModern(butPtr, &pressed);
    if (modern && butPtr->type != TYPE_BUTTON && !butPtr->indicatorOn) {
	int extraX, extraY;

	segTextGC = DrawModernSegment(butPtr, drawable, &segFont);
	relief = TK_RELIEF_FLAT;

	/* The text keeps its space inside the group, at any -anchor. */
	SegmentExtraPad(butPtr, padX, padY, &extraX, &extraY);
	padX += extraX;
	padY += extraY;
    } else if (modern && butPtr->type == TYPE_BUTTON) {
	/*
	 * The modern push button: a round fill with an edge.  The edge is in
	 * the accent color under the pointer and while pressed.  A pressed
	 * button has the accent fill and its label is in accentForeground,
	 * as a pressed ttk button.
	 */
	TkWlColor fill, edge, ring;
	int hasEdge, hasRing = 0, hot;

	hot = pressed || butPtr->state == STATE_ACTIVE;
	fill = TkWaylandXColorToColor(Tk_3DBorderColor(butPtr->normalBorder));
	if (pressed
		&& TkWlModernColor(tkwin, "accentColor", "AccentColor", &fill)) {
	    segTextGC = AccentTextGC(butPtr);
	}
	hasEdge = TkWlModernColor(tkwin,
		hot ? "accentColor" : "controlBorderColor",
		hot ? "AccentColor" : "ControlBorderColor", &edge);
	if (butPtr->flags & GOT_FOCUS) {
	    hasRing = TkWlModernColor(tkwin, "ringColor", "RingColor", &ring);
	}
	TkWlModernBox(tkwin, drawable, 0, 0, winWidth, winHeight, 2, 6.0f, 1,
		&fill, hasEdge ? &edge : NULL, hasRing ? &ring : NULL);
    }
    /* Determine image/bitmap size. */
    if (butPtr->image) {
        Tk_SizeOfImage(butPtr->image, &width, &height);
        haveImage = 1;
    } else if (butPtr->bitmap != None) {
        Tk_SizeOfBitmap(Tk_Display(butPtr->tkwin), butPtr->bitmap,
			&width, &height);
	haveImage = 1;
    }
    haveText = (butPtr->textWidth > 0 && butPtr->textHeight > 0);

    /* Handle compound button (image + text). */
    if (butPtr->compound != COMPOUND_NONE && haveImage && haveText) {
        switch (butPtr->compound) {
        case COMPOUND_TOP:
            textYOffset = height + padY;
            fullHeight = height + butPtr->textHeight + padY;
            fullWidth = (width > butPtr->textWidth) ? width : butPtr->textWidth;
            textXOffset = (fullWidth - butPtr->textWidth) / 2;
            imageXOffset = (fullWidth - width) / 2;
            break;
        case COMPOUND_BOTTOM:
            imageYOffset = butPtr->textHeight + padY;
            fullHeight = height + butPtr->textHeight + padY;
            fullWidth = (width > butPtr->textWidth) ? width : butPtr->textWidth;
            textXOffset = (fullWidth - butPtr->textWidth) / 2;
            imageXOffset = (fullWidth - width) / 2;
            break;
        case COMPOUND_LEFT:
            textXOffset = width + padX;
            fullWidth = butPtr->textWidth + padX + width;
            fullHeight = (height > butPtr->textHeight) ? height : butPtr->textHeight;
            textYOffset = (fullHeight - butPtr->textHeight) / 2;
            imageYOffset = (fullHeight - height) / 2;
            break;
        case COMPOUND_RIGHT:
            imageXOffset = butPtr->textWidth + padX;
            fullWidth = butPtr->textWidth + padX + width;
            fullHeight = (height > butPtr->textHeight) ? height : butPtr->textHeight;
            textYOffset = (fullHeight - butPtr->textHeight) / 2;
            imageYOffset = (fullHeight - height) / 2;
            break;
        case COMPOUND_CENTER:
            fullWidth = (width > butPtr->textWidth) ? width : butPtr->textWidth;
            fullHeight = (height > butPtr->textHeight) ? height : butPtr->textHeight;
            textXOffset = (fullWidth - butPtr->textWidth) / 2;
            imageXOffset = (fullWidth - width) / 2;
            textYOffset = (fullHeight - butPtr->textHeight) / 2;
            imageYOffset = (fullHeight - height) / 2;
            break;
        default:
            break;
        }

        TkComputeAnchor(butPtr->anchor, tkwin, padX, padY,
                        butPtr->indicatorSpace + fullWidth,
                        fullHeight, &x, &y);

        x += butPtr->indicatorSpace;
        ShiftByOffset(butPtr, relief, &x, &y, width, height);

        /* Draw image with offset. */
        DrawButtonImage(butPtr, x + imageXOffset, y + imageYOffset,
                        width, height, (butPtr->flags & SELECTED));

        /* Draw text with offset. */
        DrawButtonText(butPtr, x + textXOffset, y + textYOffset, segTextGC,
		segFont);
    }

    /* Image only. */
    else if (haveImage) {
        TkComputeAnchor(butPtr->anchor, tkwin, 0, 0,
                        butPtr->indicatorSpace + width,
                        height, &x, &y);

        x += butPtr->indicatorSpace;

        ShiftByOffset(butPtr, relief, &x, &y, width, height);

        DrawButtonImage(butPtr, x, y, width, height,
                        (butPtr->flags & SELECTED));
    }

    /* Text only. */
    else if (haveText) {
        TkComputeAnchor(butPtr->anchor, tkwin, padX, padY,
                        butPtr->indicatorSpace + butPtr->textWidth,
                        butPtr->textHeight, &x, &y);
        x += butPtr->indicatorSpace;
        ShiftByOffset(butPtr, relief, &x, &y,
                      butPtr->textWidth, butPtr->textHeight);
        DrawButtonText(butPtr, x, y, segTextGC, segFont);
    }

    /* Draw indicator (check/radio button). */
    if ((butPtr->type == TYPE_CHECK_BUTTON ||
        butPtr->type == TYPE_RADIO_BUTTON) &&
        butPtr->indicatorOn &&
        butPtr->indicatorDiameter > 2 * bd) {

        TkBorder *selBd = (TkBorder *)butPtr->selectBorder;
        int indType = (butPtr->type == TYPE_CHECK_BUTTON)
          ? CHECK_BUTTON : RADIO_BUTTON;

	/* Centered in the space reserved for it, as on X11. */
	int ind_x = padX
		+ (butPtr->indicatorSpace - butPtr->indicatorDiameter) / 2;
	int ind_y = winHeight / 2 - butPtr->indicatorDiameter / 2;
	DEBUG_LOG("height: %d, fullHeight = %d, winHeight = %d, "
		  "diam = %d, padY = %d, ind_y = %d",
		  height, fullHeight, winHeight, butPtr->indicatorDiameter,
		  padY, ind_y);

	if (modern) {
	    DrawModernIndicator(butPtr, drawable, ind_x, ind_y,
		    butPtr->indicatorDiameter);
	    goto indicatorDone;
	}
	XColor checkBG, checkFG, checkDisBG;
	TkParseColor(Tk_Display(butPtr->tkwin), None, "white", &checkBG);
	TkParseColor(Tk_Display(butPtr->tkwin), None, "black", &checkFG);
	TkParseColor(Tk_Display(butPtr->tkwin), None, "gray90", &checkDisBG);
        TkpDrawCheckIndicator(tkwin, butPtr->display,
	    drawable,
	    ind_x, ind_y, butPtr->normalBorder,
	    &checkBG,
	    &checkFG,
	    &checkDisBG,
	    butPtr->indicatorDiameter,
	    (butPtr->flags & SELECTED) ? 1 :
	    (butPtr->flags & TRISTATED) ? 2 : 0,
	    butPtr->state == STATE_DISABLED,
	    indType);
    }

  indicatorDone:
    if (segTextGC != NULL) {
	Tk_FreeGC(butPtr->display, segTextGC);
    }
    if (segFont != NULL) {
	Tk_FreeFont(segFont);
    }
    if (modern) {
	/* The modern look drew the border and the focus. */
	return;
    }

    /* Draw border with 3D effects. */
    if (relief != TK_RELIEF_FLAT) {
        int inset = hl;
        if (butPtr->defaultState == DEFAULT_ACTIVE) {
            /* Draw default ring for active default button. */
            Tk_Draw3DRectangle(tkwin, drawable,
                               butPtr->highlightBorder,
                               inset, inset,
                               winWidth - 2*inset,
                               winHeight - 2*inset,
                               2, TK_RELIEF_FLAT);
            inset += 2;
            Tk_Draw3DRectangle(tkwin, drawable,
                               butPtr->highlightBorder,
                               inset, inset,
                               winWidth - 2*inset,
                               winHeight - 2*inset,
                               1, TK_RELIEF_SUNKEN);
            inset += 3;

        } else if (butPtr->defaultState == DEFAULT_NORMAL) {
            /* Draw extra space for normal default button. */
            Tk_Draw3DRectangle(tkwin, drawable,
                               butPtr->highlightBorder,
                               0, 0,
                               winWidth,
                               winHeight,
                               5, TK_RELIEF_FLAT);
            inset += 5;
        }

        /* Draw main button border. */
        Tk_Draw3DRectangle(tkwin, drawable,
                           butPtr->normalBorder,
                           inset, inset,
                           winWidth - 2*inset,
                           winHeight - 2*inset,
                           bd, relief);
    }

    /* Draw focus highlight. */
    if (hl > 0 && butPtr->flags & GOT_FOCUS) {
        if (butPtr->defaultState == DEFAULT_NORMAL) {
            TkDrawInsetFocusHighlight(tkwin, butPtr->normalTextGC, hl, drawable, 5);
        } else  {
	    Tk_DrawFocusHighlight(tkwin, butPtr->normalTextGC, hl, drawable);
        }
    }
}

/*
 * -------------------------------------------------------------------------
 * TkpComputeButtonGeometry --
 *
 *      Calculate button geometry requirements.
 *
 * Results:
 *      Sets geometry request for button window.
 *
 * Side effects:
 *      May request window resize.
 * ------------------------------------------------------------------------
 */

void
TkpComputeButtonGeometry(
    TkButton *butPtr)	/* Button whose geometry may have changed. */
{
    int width = 0, height = 0, avgWidth = 0, txtWidth = 0, txtHeight = 0;
    int haveImage = 0, haveText = 0;
    Tk_FontMetrics fm;
    int padX, padY, borderWidth, highlightWidth, wrapLength;
    int butPtrWidth, butPtrHeight;
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->highlightWidthObj,
			&highlightWidth);
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->borderWidthObj,
			&borderWidth);
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->padXObj, &padX);
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->padYObj, &padY);
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->wrapLengthObj,
			&wrapLength);
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->widthObj, &butPtrWidth);
    Tk_GetPixelsFromObj(NULL, butPtr->tkwin, butPtr->heightObj, &butPtrHeight);

    butPtr->inset = highlightWidth + borderWidth;
    /*
     * Leave room for the default ring if needed.
     */
    if (butPtr->defaultState != DEFAULT_DISABLED) {
        butPtr->inset += 5;
    }
    /*
     * Set the initialwidth and height to the image dimensions,
     * if there is an image.
     */
    butPtr->indicatorSpace = 0;
    if (butPtr->image != NULL) {
        Tk_SizeOfImage(butPtr->image, &width, &height);
        haveImage = 1;
    } else if (butPtr->bitmap != None) {
        Tk_SizeOfBitmap(Tk_Display(butPtr->tkwin), butPtr->bitmap,
			&width, &height);
        haveImage = 1;
    }
    /* Compute the text layout for buttons with text. */
    if (haveImage == 0 || butPtr->compound != COMPOUND_NONE) {
        Tk_FreeTextLayout(butPtr->textLayout);

        butPtr->textLayout = Tk_ComputeTextLayout(butPtr->tkfont,
                Tcl_GetString(butPtr->textPtr), TCL_INDEX_NONE, wrapLength,
                butPtr->justify, 0, &butPtr->textWidth, &butPtr->textHeight);
	if (butPtr->type == TYPE_LABEL && butPtr->angle != 0.0) {
	    TkAdjustAngledTextLayout(butPtr->angle, &butPtr->textWidth,
		    &butPtr->textHeight, &butPtr->xoffset, &butPtr->yoffset);
	}

        txtWidth = butPtr->textWidth;
        txtHeight = butPtr->textHeight;
        avgWidth = Tk_TextWidth(butPtr->tkfont, "0", 1);
        Tk_GetFontMetrics(butPtr->tkfont, &fm);
        haveText = (txtWidth != 0 && txtHeight != 0);
    }
    if (butPtr->compound != COMPOUND_NONE && haveImage && haveText) {
    /*
     * Buttons with both image and text.
     *
     * If a button has both an image and text the arrangement of
     * those components is controlled by the value of the compound
     * option which must not be COMPOUND_NONE.
     *
     * If a compound option is specified for a button which
     * does not have both image and text we ignore it.
     *
     * Currently width and height are set to the image size. Now we
     * adjust the dimensions by adding text dimensions according to
     * the value of the compound option.
     *
     */
        switch ((enum compound) butPtr->compound) {
        case COMPOUND_TOP:
        case COMPOUND_BOTTOM:
            /*
             * Image is above or below text.
             */
            height += txtHeight + padY;
            width = (width > txtWidth ? width : txtWidth);
            break;
        case COMPOUND_LEFT:
        case COMPOUND_RIGHT:
            /*
             * Image is left or right of text.
             */
            width += txtWidth + padX;
            height = (height > txtHeight ? height : txtHeight);
            break;
        case COMPOUND_CENTER:
            /*
             * Image and text are superimposed.
             */
            width = (width > txtWidth ? width : txtWidth);
            height = (height > txtHeight ? height : txtHeight);
            break;
        case COMPOUND_NONE:
            break;
        }
	/*
	 * For compound buttons, the user-specified width or height
	 * is given in pixels.
	 */
        if (butPtrWidth > 0) {
            width = butPtrWidth;
        }
        if (butPtrHeight > 0) {
            height = butPtrHeight;
        }
	/*
	 * For check buttons or radio buttons which have an indicator
	 * compute the additional space needed by the indicator and
	 * record the indicator diameter in the button struct.
	 */
        if ((butPtr->type >= TYPE_CHECK_BUTTON) && butPtr->indicatorOn) {
	    /* The indicator is sized from the height, as on X11. */
	    butPtr->indicatorSpace = height;
            if (butPtr->type == TYPE_CHECK_BUTTON) {
		butPtr->indicatorDiameter = (65*height)/100;
            } else {
		butPtr->indicatorDiameter = (75*height)/100;
            }
        }
        width += 2 * padX;
        height += 2 * padY;
    } else {
        if (haveImage) {
	    /*
	     * For image-only buttons the width and height options are
	     * given in pixels.
	     */
            if (butPtrWidth > 0) {
                width = butPtrWidth;
            }
            if (butPtrHeight > 0) {
                height = butPtrHeight;
            }
            if ((butPtr->type >= TYPE_CHECK_BUTTON) && butPtr->indicatorOn) {
		/* The indicator is sized from the height, as on X11. */
		butPtr->indicatorSpace = height;
                if (butPtr->type == TYPE_CHECK_BUTTON) {
		    butPtr->indicatorDiameter = (65*height)/100;
                } else {
		    butPtr->indicatorDiameter = (75*height)/100;
		}
            }
        } else {
	   /* For text-only buttons the user-specified width or height
	    * the distance unit is the average width of a character in
	    * the current font, and we want the indicator of a check
	    * or radio button to be the same as the linespace value for
	    * the current font.
	    */
            width = txtWidth;
            height = txtHeight;
            if (butPtrWidth > 0) {
                width = butPtrWidth * avgWidth;
            }
            if (butPtrHeight > 0) {
                height = butPtrHeight * fm.linespace;
            }
	    if (butPtrWidth > 0 && butPtrHeight > 0 &&
		    butPtr->type == TYPE_LABEL && butPtr->angle != 0.0) {
		TkAdjustAngledTextLayout(butPtr->angle, &width, &height,
			NULL, NULL);
	    }
            if ((butPtr->type >= TYPE_CHECK_BUTTON) && butPtr->indicatorOn) {
                butPtr->indicatorDiameter = fm.linespace;
                butPtr->indicatorSpace = butPtr->indicatorDiameter + avgWidth;
            }
        }
    }

    /*
     * When issuing the geometry request, add extra space for the indicator,
     * if any, and for the border and padding, plus two extra pixels so the
     * display can be offset by 1 pixel in either direction for the raised or
     * lowered effect.
     */

    if ((butPtr->image == NULL) && (butPtr->bitmap == None)) {
        width += 2 * padX;
        height += 2 * padY;
    }
    if ((butPtr->type == TYPE_BUTTON) && !Tk_StrictMotif(butPtr->tkwin)) {
        width += 2;
        height += 2;
    }
    if (butPtr->type >= TYPE_CHECK_BUTTON && !butPtr->indicatorOn) {
	int pressed;

	if (ButtonModern(butPtr, &pressed)) {
	    /*
	     * A segment of a segmented control: SEGMENT_PAD_X and
	     * SEGMENT_PAD_Y between the edge of the group and the text.  The
	     * edge is SEGMENT_INSET inside the window.  A larger -padx or
	     * -pady of the script wins, and a -width or -height of the script
	     * stays exact.
	     */
	    int extraX, extraY;

	    SegmentExtraPad(butPtr, padX, padY, &extraX, &extraY);
	    if (butPtrWidth <= 0) {
		width += 2 * extraX;
	    }
	    if (butPtrHeight <= 0) {
		height += 2 * extraY;
	    }
	}
    }
    Tk_GeometryRequest(butPtr->tkwin, (int) (width + butPtr->indicatorSpace
            + 2 * butPtr->inset), (int) (height + 2 * butPtr->inset));
    Tk_SetInternalBorder(butPtr->tkwin, butPtr->inset);
}

/*
 * -------------------------------------------------------------------------
 * TkpButtonWorldChanged --
 *
 *      Wayland replacement for TkButtonWorldChanged. Sets up GCs for text
 *      and image drawing without touching any X11 bitmap/stipple machinery.
 *      Uses Wayland/NanoVG drawing primitives.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      GCs reallocated; display list redraw scheduled.
 * ------------------------------------------------------------------------
 */

void
TkpButtonWorldChanged(void *instanceData)
{
    XGCValues gcValues;
    GC newGC;
    unsigned long mask;
    TkButton *butPtr = (TkButton *) instanceData;

    /* Normal text GC. */
    gcValues.foreground = butPtr->normalFg->pixel;
    gcValues.background = Tk_3DBorderColor(butPtr->normalBorder)->pixel;
    gcValues.font = Tk_FontId(butPtr->tkfont);
    gcValues.graphics_exposures = False;
    mask = GCForeground | GCBackground | GCFont | GCGraphicsExposures;
    newGC = Tk_GetGC(butPtr->tkwin, mask, &gcValues);
    if (butPtr->normalTextGC != NULL) {
        Tk_FreeGC(butPtr->display, butPtr->normalTextGC);
	butPtr->normalTextGC = NULL;
    }
    butPtr->normalTextGC = newGC;

    /* Active text GC. */
    gcValues.foreground = butPtr->activeFg->pixel;
    gcValues.background = Tk_3DBorderColor(butPtr->activeBorder)->pixel;
    newGC = Tk_GetGC(butPtr->tkwin, mask, &gcValues);
    if (butPtr->activeTextGC != NULL) {
        Tk_FreeGC(butPtr->display, butPtr->activeTextGC);
	butPtr->activeTextGC = NULL;
    }
    butPtr->activeTextGC = newGC;

    /*
     * Disabled text GC - Wayland implementation
     *
     * On Wayland, we cannot use X11 stipple bitmaps.
     * The disabled state will be handled by the compositor
     * or through visual effects. We use the disabledFg color
     * if specified, otherwise fall back to normal colors.
     */
    if (butPtr->disabledFg != NULL) {
        gcValues.foreground = butPtr->disabledFg->pixel;
        gcValues.background = Tk_3DBorderColor(butPtr->normalBorder)->pixel;
        newGC = Tk_GetGC(butPtr->tkwin, mask, &gcValues);
    } else {
        /* No disabledFg: use normal colors */
        gcValues.foreground = butPtr->normalFg->pixel;
        gcValues.background = Tk_3DBorderColor(butPtr->normalBorder)->pixel;
        newGC = Tk_GetGC(butPtr->tkwin, mask, &gcValues);
    }

    if (butPtr->disabledGC != NULL) {
        Tk_FreeGC(butPtr->display, butPtr->disabledGC);
		butPtr->disabledGC = NULL;
    }
    butPtr->disabledGC = newGC;

    /*
     * Do NOT create gray50 stipple bitmap.
     * Set butPtr->gray to None to indicate no stipple available.
     * The stipple effect for disabled buttons will be handled
     * by the Wayland compositor or through NanoVG effects.
     */
    if (butPtr->gray != None) {
        /* If there was a previous stipple bitmap, free it */
        Tk_FreeBitmap(butPtr->display, butPtr->gray);
        butPtr->gray = None;
    }

    /* Recompute geometry with new settings. */
    TkpComputeButtonGeometry(butPtr);

    /* Schedule redraw if needed. */
    if ((butPtr->tkwin != NULL) && Tk_IsMapped(butPtr->tkwin)
            && !(butPtr->flags & REDRAW_PENDING)) {
        Tcl_DoWhenIdle(TkpDisplayButton, butPtr);
        butPtr->flags |= REDRAW_PENDING;
    }
}

/*
 * -------------------------------------------------------------------------
 * TkpDrawCheckIndicator --
 *
 *      Called by DisplayButton to draw the indicator for a check
 *      button or radio button.  In spite of the name, this is not
 *      a stub function and it is not called from generic code.  It
 *      is also used by the menu code.
 *
 * Results:
 *      None.
 *
 * Side effects:
 *      Draws indicator on the specified drawable.
 * ------------------------------------------------------------------------
 */

void
TkpDrawCheckIndicator(
    Tk_Window tkwin,
    TCL_UNUSED(Display *),
    Drawable d,
    int x,
    int y,
    TCL_UNUSED(Tk_3DBorder),  /* bgBorder */
    XColor *indicatorColor,   /* Color of background square or circle. */
    XColor *selectColor,      /* Color of center dot or checkmark. */
    XColor *disColor,         /* Color of background for a disabled widget. */
    int indicatorSize,        /* Diameter of circle, side of square. */
    int on,
    int disabled,
    int mode)                 /* Check or radio */
{
    TkWaylandDrawingContext dc = {0};

    if (TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
        return;
    }

    int size = indicatorSize;

    /* Background square/circle. */
    TkWlRBeginPath(dc.r);
    if (mode == RADIO_BUTTON || mode == RADIO_MENU) {
        TkWlRCircle(dc.r, x + size/2, y + size/2, size/2);
    } else {
        TkWlRRect(dc.r, x, y, size, size);
    }

    if (disabled && disColor) {
        TkWlRFillColor(dc.r, TkWaylandXColorToColor(disColor));
    } else {
        TkWlRFillColor(dc.r, TkWaylandXColorToColor(indicatorColor));
    }
    TkWlRFill(dc.r);
    TkWlRStrokeColor(dc.r, TkWaylandXColorToColor(selectColor));
    TkWlRStrokeWidth(dc.r, 1.0f);
    TkWlRStroke(dc.r);

    /* Draw check / radio dot / tristate. */
    if (on == 1) {
        if (mode == CHECK_BUTTON || mode == CHECK_MENU) {
            TkWlRBeginPath(dc.r);
            TkWlRMoveTo(dc.r, x + size/4, y + size/2);
            TkWlRLineTo(dc.r, x + size/2, y + 3*size/4);
            TkWlRLineTo(dc.r, x + 3*size/4, y + size/4);
            TkWlRStrokeColor(dc.r, TkWaylandXColorToColor(selectColor));
            TkWlRStrokeWidth(dc.r, 2.0f);
            TkWlRStroke(dc.r);
        } else {
            TkWlRBeginPath(dc.r);
            TkWlRCircle(dc.r, x + size/2, y + size/2, size/4);
            TkWlRFillColor(dc.r, TkWaylandXColorToColor(selectColor));
            TkWlRFill(dc.r);
        }
    } else if (on == 2) {  /* tristate */
        TkWlRBeginPath(dc.r);
        TkWlRMoveTo(dc.r, x + size/4, y + size/2);
        TkWlRLineTo(dc.r, x + 3*size/4, y + size/2);
        TkWlRStrokeColor(dc.r, TkWaylandXColorToColor(selectColor));
        TkWlRStrokeWidth(dc.r, 2.0f);
        TkWlRStroke(dc.r);
    }
    TkWaylandEndDraw(&dc);
}

/*
 *----------------------------------------------------------------------
 *
 * TkpButtonSetDefaults --
 *
 *	This procedure is invoked before option tables are created for buttons.
 *	It modifies some of the default values to match the current values
 *	defined for this platform.
 *
 * Results:
 *	Some of the default values in *specPtr are modified.
 *
 * Side effects:
 *	No-op on Wayland.
 *
 *----------------------------------------------------------------------
 */

void
TkpButtonSetDefaults()
{
    /*No-op.*/
}


/*
 *----------------------------------------------------------------------
 *
 * TkpDestroyButton --
 *
 *	Free data structures associated with the button control.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Restores the default control state.
 *
 *----------------------------------------------------------------------
 */

void
TkpDestroyButton(
    TkButton *butPtr)
{
 /* no-op */
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 */
