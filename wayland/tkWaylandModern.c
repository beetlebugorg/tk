/*
 * tkWaylandModern.c --
 *
 *	The modern look of the classic widgets on Wayland.  The theme script
 *	(library/ttk/modernTheme.tcl) puts the colors of the scheme in the
 *	option database, at priority widgetDefault:
 *
 *	modernLook	 1: the classic widgets draw the modern look.
 *	surroundColor	 The color around a round shape: the background.
 *	controlBorderColor The edge of a control.
 *	chevronColor	 Chevrons and arrows.
 *
 *	The draw procedures of the widgets call these helpers.  A widget
 *	draws the modern look only when the option modernLook is 1 and the
 *	script did not set an option of the old look (-relief, -borderwidth,
 *	-background): TkWlModernIsDefault tells that.  Else the widget draws
 *	the classic way.  The options and the geometry do not change.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkInt.h"
#include "tkWaylandInt.h"

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernLook --
 *
 *	Tells if the option database asks for the modern look for a widget.
 *
 * Results:
 *	1 when the option modernLook of the widget is "1", else 0.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

int
TkWlModernLook(
    Tk_Window tkwin)
{
    Tk_Uid value;

    if (tkwin == NULL) {
	return 0;
    }
    value = Tk_GetOption(tkwin, "modernLook", "ModernLook");
    return value != NULL && strcmp(value, "1") == 0;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernColor --
 *
 *	Reads a color of the modern look from the option database.
 *
 * Results:
 *	1 and the color in *colorPtr, or 0 when the option has no value.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

int
TkWlModernColor(
    Tk_Window tkwin,
    const char *name,
    const char *className,
    TkWlColor *colorPtr)
{
    Tk_Uid value = Tk_GetOption(tkwin, name, className);
    XColor *xc;

    if (value == NULL || *value == '\0') {
	return 0;
    }
    xc = Tk_GetColor(NULL, tkwin, value);
    if (xc == NULL) {
	return 0;
    }
    *colorPtr = TkWaylandXColorToColor(xc);
    Tk_FreeColor(xc);
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernIsDefault --
 *
 *	Tells if an option has the value that the option database gives, or
 *	the default DFLT when the database has none.  A value that a script
 *	set differs, unless the script set the same value.
 *
 * Results:
 *	1 when the value is the default, else 0.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

int
TkWlModernIsDefault(
    Tk_Window tkwin,
    const char *value,
    const char *name,
    const char *className,
    const char *dflt)
{
    Tk_Uid db;

    if (value == NULL) {
	return 1;
    }
    db = Tk_GetOption(tkwin, name, className);
    if (db != NULL && *db != '\0') {
	return strcmp(value, db) == 0;
    }
    return dflt != NULL && strcmp(value, dflt) == 0;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernBox --
 *
 *	Draws a round box in the parcel X, Y, W, H of a drawable:
 *
 *	- the color around the box (surroundColor), when SURROUND is set;
 *	- the fill FILL, when it is not NULL;
 *	- an edge of one pixel in EDGE, when it is not NULL;
 *	- a focus ring of 2 pixels in RING on the outside of the parcel,
 *	  when RING is not NULL.
 *
 *	The box is INSET pixels inside the parcel, so that the ring has room:
 *	the ring is INSET pixels wide, at most 2.
 *	The color around the box is a fill with the box as a hole, so that it
 *	does not cover what is in the box.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Draws into D.
 *
 *----------------------------------------------------------------------
 */

void
TkWlModernBox(
    Tk_Window tkwin,
    Drawable d,
    int x, int y, int w, int h,
    int inset,
    float radius,
    int surround,
    const TkWlColor *fill,
    const TkWlColor *edge,
    const TkWlColor *ring)
{
    TkWaylandDrawingContext dc;
    TkWlColor c;
    float in = (float) inset;
    float bx = x + in, by = y + in, bw = w - 2 * in, bh = h - 2 * in;
    float r = radius;

    if (bw <= 0 || bh <= 0
	    || TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    if (r > bw / 2) r = bw / 2;
    if (r > bh / 2) r = bh / 2;
    if (surround && TkWlModernColor(tkwin, "surroundColor", "SurroundColor",
	    &c)) {
	TkWlRBeginPath(dc.r);
	TkWlRRect(dc.r, (float) x, (float) y, (float) w, (float) h);
	TkWlRRoundedRect(dc.r, bx, by, bw, bh, r);
	TkWlRPathWinding(dc.r, TKWL_CW);
	TkWlRFillColor(dc.r, c);
	TkWlRFill(dc.r);
    }
    if (fill) {
	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, bx, by, bw, bh, r);
	TkWlRFillColor(dc.r, *fill);
	TkWlRFill(dc.r);
    }
    if (edge) {
	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, bx + 0.5f, by + 0.5f, bw - 1, bh - 1,
		r > 0.5f ? r - 0.5f : 0);
	TkWlRStrokeWidth(dc.r, 1.0f);
	TkWlRStrokeColor(dc.r, *edge);
	TkWlRStroke(dc.r);
    }
    if (ring && in > 0) {
	float rw = in > 2.0f ? 2.0f : in;

	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, x + rw / 2, y + rw / 2, w - rw, h - rw,
		r + in - rw / 2);
	TkWlRStrokeWidth(dc.r, rw);
	TkWlRStrokeColor(dc.r, *ring);
	TkWlRStroke(dc.r);
    }
    TkWaylandEndDraw(&dc);
}
