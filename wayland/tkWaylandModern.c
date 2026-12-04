/*
 * tkWaylandModern.c --
 *
 *	The modern look of the classic widgets on Wayland.  The theme script
 *	(library/ttk/modernTheme.tcl) puts the colors of the scheme in the
 *	option database, at priority widgetDefault:
 *
 *	modernLook	 1: the classic widgets draw the modern look.
 *	surroundColor	 The color around a round shape: the background.
 *	borderColor	 The edge of a field or a button.
 *	accentColor	 The edge of a hovered or focused field, and the fill of
 *			 a selected indicator.
 *	accentForeground The mark on a selected indicator.
 *	ringColor	 The focus ring.
 *	hoverColor	 The fill of a hovered or pressed flat shape.
 *	chevronColor	 Chevrons and arrows.
 *	thumbColor, thumbHoverColor, trackColor, knobColor
 *			 The parts of scroll bars and scales.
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
#include "tkEntry.h"
#include "default.h"
#include "tkWaylandInt.h"

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernLook --
 *
 *	Tells if the option database asks for the modern look for a widget.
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

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernFill --
 *
 *	Fills a rectangle, a round rectangle, or a circle (RADIUS < 0 gives
 *	a circle in the parcel), with an edge of one pixel when EDGE is not
 *	NULL.
 *
 *----------------------------------------------------------------------
 */

void
TkWlModernFill(
    Drawable d,
    float x, float y, float w, float h,
    float radius,
    const TkWlColor *fill,
    const TkWlColor *edge)
{
    TkWaylandDrawingContext dc;

    if (w <= 0 || h <= 0 || TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    if (radius > w / 2) radius = w / 2;
    if (radius > h / 2) radius = h / 2;
    if (fill) {
	TkWlRBeginPath(dc.r);
	if (radius < 0) {
	    TkWlRCircle(dc.r, x + w / 2, y + h / 2, (w < h ? w : h) / 2);
	} else {
	    TkWlRRoundedRect(dc.r, x, y, w, h, radius);
	}
	TkWlRFillColor(dc.r, *fill);
	TkWlRFill(dc.r);
    }
    if (edge) {
	TkWlRBeginPath(dc.r);
	if (radius < 0) {
	    TkWlRCircle(dc.r, x + w / 2, y + h / 2,
		    (w < h ? w : h) / 2 - 0.5f);
	} else {
	    TkWlRRoundedRect(dc.r, x + 0.5f, y + 0.5f, w - 1, h - 1,
		    radius > 0.5f ? radius - 0.5f : 0);
	}
	TkWlRStrokeWidth(dc.r, 1.0f);
	TkWlRStrokeColor(dc.r, *edge);
	TkWlRStroke(dc.r);
    }
    TkWaylandEndDraw(&dc);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernMark --
 *
 *	Draws a mark in the parcel of an indicator: KIND 0 is a check mark,
 *	1 a dash, 2 a chevron that points down, 3 a chevron that points up,
 *	4 left, 5 right.
 *
 *----------------------------------------------------------------------
 */

void
TkWlModernMark(
    Drawable d,
    float x, float y, float s,
    int kind,
    TkWlColor color)
{
    TkWaylandDrawingContext dc;
    float cx = x + s / 2, cy = y + s / 2, a = s * 0.22f;

    if (TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    TkWlRBeginPath(dc.r);
    switch (kind) {
    case 0:
	TkWlRMoveTo(dc.r, x + s * 0.27f, y + s * 0.52f);
	TkWlRLineTo(dc.r, x + s * 0.44f, y + s * 0.69f);
	TkWlRLineTo(dc.r, x + s * 0.74f, y + s * 0.33f);
	break;
    case 1:
	TkWlRMoveTo(dc.r, x + s * 0.28f, cy);
	TkWlRLineTo(dc.r, x + s * 0.72f, cy);
	break;
    case 2:
	TkWlRMoveTo(dc.r, cx - a, cy - a / 2);
	TkWlRLineTo(dc.r, cx, cy + a / 2);
	TkWlRLineTo(dc.r, cx + a, cy - a / 2);
	break;
    case 3:
	TkWlRMoveTo(dc.r, cx - a, cy + a / 2);
	TkWlRLineTo(dc.r, cx, cy - a / 2);
	TkWlRLineTo(dc.r, cx + a, cy + a / 2);
	break;
    case 4:
	TkWlRMoveTo(dc.r, cx + a / 2, cy - a);
	TkWlRLineTo(dc.r, cx - a / 2, cy);
	TkWlRLineTo(dc.r, cx + a / 2, cy + a);
	break;
    default:
	TkWlRMoveTo(dc.r, cx - a / 2, cy - a);
	TkWlRLineTo(dc.r, cx + a / 2, cy);
	TkWlRLineTo(dc.r, cx - a / 2, cy + a);
	break;
    }
    TkWlRLineCap(dc.r, TKWL_ROUND);
    TkWlRLineJoin(dc.r, TKWL_ROUND);
    TkWlRStrokeWidth(dc.r, kind < 2 ? 2.0f : 1.5f);
    TkWlRStrokeColor(dc.r, color);
    TkWlRStroke(dc.r);
    TkWlRLineCap(dc.r, TKWL_BUTT);
    TkWlRLineJoin(dc.r, TKWL_MITER);
    TkWaylandEndDraw(&dc);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandDrawModernField --
 *
 *	Draws the border and the focus of a field (a listbox, a text) with
 *	the modern look, in place of a 3D border and a highlight.  The
 *	generic code calls it.  RELIEF, BD, and BG are the values of the
 *	options of the widget, and DRELIEF and DBD their defaults.
 *
 * Results:
 *	1 when it drew, 0 when the widget must draw the classic way.
 *
 *----------------------------------------------------------------------
 */

int
TkWaylandDrawModernField(
    Tk_Window tkwin,
    Drawable d,
    const char *relief,
    const char *dRelief,
    const char *bd,
    const char *dBd,
    const char *bg,
    int focus)
{
    TkWlColor edge, ring;
    int hasEdge, hasRing = 0;

    if (!TkWlModernLook(tkwin)
	    || !TkWlModernIsDefault(tkwin, relief, "relief", "Relief",
		    dRelief)
	    || !TkWlModernIsDefault(tkwin, bd, "borderWidth",
		    "BorderWidth", dBd)
	    || !TkWlModernIsDefault(tkwin, bg, "background", "Background",
		    NULL)) {
	return 0;
    }
    if (focus) {
	hasEdge = TkWlModernColor(tkwin, "accentColor", "AccentColor", &edge);
	hasRing = TkWlModernColor(tkwin, "ringColor", "RingColor", &ring);
    } else {
	hasEdge = TkWlModernColor(tkwin, "borderColor", "BorderColor", &edge);
    }
    TkWlModernBox(tkwin, d, 0, 0, Tk_Width(tkwin), Tk_Height(tkwin), 1,
	    6.0f, 1, NULL, hasEdge ? &edge : NULL, hasRing ? &ring : NULL);
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * EntryModern --
 *
 *	Tells if an entry or a spinbox has the modern look: the option
 *	database asks for it, and the script did not set -relief,
 *	-borderwidth, or -background.
 *
 *----------------------------------------------------------------------
 */

static int
EntryModern(
    Entry *entryPtr)
{
    Tk_Window tkwin = entryPtr->tkwin;

    return TkWlModernLook(tkwin)
	    && TkWlModernIsDefault(tkwin, Tk_NameOfRelief(entryPtr->relief),
		    "relief", "Relief", DEF_ENTRY_RELIEF)
	    && TkWlModernIsDefault(tkwin,
		    Tcl_GetString(entryPtr->borderWidthObj), "borderWidth",
		    "BorderWidth", DEF_ENTRY_BORDER_WIDTH)
	    && TkWlModernIsDefault(tkwin,
		    Tk_NameOf3DBorder(entryPtr->normalBorder), "background",
		    "Background", NULL);
}

/*
 *----------------------------------------------------------------------
 *
 * TkpDrawEntryBorderAndFocus --
 *
 *	Draws the border and the focus of an entry or a spinbox with the
 *	modern look: a round edge, in the accent color with a focus ring
 *	when the widget has the focus.
 *
 * Results:
 *	True when it drew, false when the entry draws the classic way.
 *
 *----------------------------------------------------------------------
 */

bool
TkpDrawEntryBorderAndFocus(
    Entry *entryPtr,
    Drawable d,
    TCL_UNUSED(bool))
{
    if (!EntryModern(entryPtr)) {
	return false;
    }
    return TkWaylandDrawModernField(entryPtr->tkwin, d, NULL, NULL, NULL,
	    NULL, NULL, (entryPtr->flags & GOT_FOCUS) != 0) != 0;
}

/*
 *----------------------------------------------------------------------
 *
 * TkpDrawSpinboxButtons --
 *
 *	Draws the buttons of a spinbox with the modern look: a chevron up
 *	and a chevron down, with a round fill under the pointer.
 *
 * Results:
 *	1 when it drew, 0 when the spinbox draws the classic way.
 *
 *----------------------------------------------------------------------
 */

int
TkpDrawSpinboxButtons(
    Spinbox *sbPtr,
    Pixmap d)
{
    Entry *entryPtr = (Entry *) sbPtr;
    Tk_Window tkwin = entryPtr->tkwin;
    int inset, startx, height, i;
    TkWlColor chevron, hover;
    int hasHover;

    if (!EntryModern(entryPtr)
	    || !TkWlModernColor(tkwin, "chevronColor", "ChevronColor",
		    &chevron)) {
	return 0;
    }
    hasHover = TkWlModernColor(tkwin, "hoverColor", "HoverColor", &hover);
    inset = entryPtr->inset - 1;
    startx = Tk_Width(tkwin) - (entryPtr->xWidth + inset);
    height = (Tk_Height(tkwin) - 2 * inset) / 2;
    if (entryPtr->state == STATE_DISABLED) {
	chevron.a *= 0.5f;
    }
    for (i = 0; i < 2; i++) {
	int element = i ? SEL_BUTTONDOWN : SEL_BUTTONUP;
	float y = (float) (inset + i * height);
	float s = (float) (entryPtr->xWidth < height
		? entryPtr->xWidth : height);

	if (hasHover && (sbPtr->selElement == element
		|| sbPtr->curElement == element)) {
	    TkWlModernFill(d, (float) startx + 1, y + 1,
		    (float) entryPtr->xWidth - 2, (float) height - 2, 4.0f,
		    &hover, NULL);
	}
	TkWlModernMark(d, startx + (entryPtr->xWidth - s) / 2.0f,
		y + (height - s) / 2.0f, s, i ? 2 : 3, chevron);
    }
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWaylandDrawModernFrame --
 *
 *	Draws the border of a labelframe with the modern look: a round edge
 *	of one pixel, radius 10, in the parcel X, Y, W, H.  The generic code
 *	calls it.
 *
 * Results:
 *	1 when it drew, 0 when the frame must draw the classic way.
 *
 *----------------------------------------------------------------------
 */

int
TkWaylandDrawModernFrame(
    Tk_Window tkwin,
    Drawable d,
    const char *relief,
    const char *dRelief,
    const char *bd,
    const char *dBd,
    int x, int y, int w, int h)
{
    TkWlColor edge;

    if (!TkWlModernLook(tkwin)
	    || !TkWlModernIsDefault(tkwin, relief, "relief", "Relief",
		    dRelief)
	    || !TkWlModernIsDefault(tkwin, bd, "borderWidth", "BorderWidth",
		    dBd)
	    || !TkWlModernColor(tkwin, "borderColor", "BorderColor", &edge)) {
	return 0;
    }
    TkWlModernFill(d, (float) x, (float) y, (float) w, (float) h, 10.0f,
	    NULL, &edge);
    return 1;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlModernCanvasItem --
 *
 *	Gives a new text or line item of a canvas the text color of the
 *	theme, when the theme is dark.  The default fill of these items is
 *	black, and a canvas with no -background gets the background of the
 *	theme: in the dark scheme the item is then black on a dark canvas.
 *	Only an item with no -fill in its create command changes, in a
 *	canvas with the modern look and the default background.  In the
 *	light scheme nothing changes: the item stays black.
 *
 *----------------------------------------------------------------------
 */

void
TkWlModernCanvasItem(
    Tk_Window tkwin,
    const char *bg,
    Tcl_Interp *interp,
    Tk_Canvas canvas,
    Tk_Item *itemPtr,
    Tcl_Size objc,
    Tcl_Obj *const objv[])
{
    const char *type = itemPtr->typePtr->name;
    const char *fg;
    XColor *xc;
    Tcl_Size i;
    int dark;

    if ((strcmp(type, "text") != 0 && strcmp(type, "line") != 0)
	    || !TkWlModernLook(tkwin)
	    || !TkWlModernIsDefault(tkwin, bg, "background", "Background",
		    NULL)) {
	return;
    }
    for (i = 0; i < objc; i++) {
	Tcl_Size len;
	const char *arg = Tcl_GetStringFromObj(objv[i], &len);

	if (len >= 3 && strncmp(arg, "-fill", len) == 0) {
	    return;
	}
    }
    fg = Tk_GetOption(tkwin, "foreground", "Foreground");
    if (fg == NULL || (xc = Tk_GetColor(NULL, tkwin, fg)) == NULL) {
	return;
    }
    dark = (0.299 * xc->red + 0.587 * xc->green + 0.114 * xc->blue)
	    > 0.5 * 65535;
    Tk_FreeColor(xc);
    if (dark) {
	Tcl_Obj *args[2];

	args[0] = Tcl_NewStringObj("-fill", -1);
	args[1] = Tcl_NewStringObj(fg, -1);
	Tcl_IncrRefCount(args[0]);
	Tcl_IncrRefCount(args[1]);
	if (itemPtr->typePtr->configProc(interp, canvas, itemPtr, 2, args,
		TK_CONFIG_ARGV_ONLY) != TCL_OK) {
	    Tcl_ResetResult(interp);
	}
	Tcl_DecrRefCount(args[0]);
	Tcl_DecrRefCount(args[1]);
    }
}
