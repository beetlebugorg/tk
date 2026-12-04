/*
 * ttkWaylandTheme.c --
 *
 *	The elements of the "modern" ttk theme of the Wayland port.  They
 *	draw with the renderer of the port, so that their corners are round
 *	and their edges are smooth:
 *
 *	Modern.border	 A fill with round corners and a 1 pixel edge, and a
 *			 focus ring outside the edge when -ringcolor is set.
 *	Modern.field	 The same, with the fill from -fieldbackground.
 *			 The element always keeps the space of the ring, so
 *			 that the layout does not move when the ring shows.
 *	Checkbutton.indicator
 *			 The box of a check button: a mark when selected, a
 *			 dash when alternate.
 *	Radiobutton.indicator
 *			 The circle of a radio button: a dot when selected.
 *	Switch.indicator A track with round ends and a round knob, for the
 *			 style Switch.TCheckbutton: the knob is at the right
 *			 when selected.  The three indicators draw the focus
 *			 ring round their shape when -ringcolor is set.
 *	Modern.pill	 A fill with round ends, for the thumb of a scroll
 *			 bar, the slider of a scale, and the bar of a progress
 *			 bar.
 *	Modern.trough	 The same, with options -troughcolor and others, for
 *			 the troughs.
 *	Modern.underline A bar at the bottom of the parcel, for the selected
 *			 tab of a notebook.
 *	Notebook.tab	 Nothing: the tab of clam fills its box over the
 *			 edge of the pane.
 *	Modern.downchevron, Modern.upchevron
 *			 A chevron, for the arrows of a combobox and a spin
 *			 box.
 *
 *	The theme also registers these elements under the names of the
 *	elements of the layouts of its parent, "clam": Button.border,
 *	Entry.field, Checkbutton.indicator, Scrollbar.thumb, and others.  So
 *	the layouts of clam use them.
 *
 *	All colors and sizes are element options, so "ttk::style configure"
 *	and "ttk::style map" set them.  library/ttk/modernTheme.tcl makes
 *	the theme from these elements.  The defaults below are the light
 *	colors of the palette of the theme (border-strong, surface, accent).
 *
 *	The command ::tk::wayland::appearance reads the appearance settings
 *	of the desktop from the settings portal over D-Bus: the color
 *	scheme, the contrast, the accent color, and reduced motion.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkInt.h"
#include "ttk/ttkTheme.h"
#include "ttk/ttkWidget.h"
#include "tkWaylandInt.h"
#include <systemd/sd-bus.h>

/*
 *----------------------------------------------------------------------
 * GetColor, GetInt --
 *
 *	Read a color option and a size option of an element.  Some color
 *	options are strings, so that they can be empty: an empty value gives
 *	0, and the part is not drawn.  The color is allocated from the object,
 *	so the object keeps the color and the name is not parsed again at the
 *	next draw.
 *
 * Results:
 *	GetColor gives 1 and the color in *colorPtr, or 0 for an empty
 *	value or a name that is not a color.  GetInt gives the size in pixels,
 *	or dflt.
 *
 * Side effects:
 *	None.
 *----------------------------------------------------------------------
 */

static int
GetColor(
    Tk_Window tkwin,
    Tcl_Obj *obj,
    TkWlColor *colorPtr)
{
    XColor *xc;
    Tcl_Size length;

    if (obj == NULL) {
	return 0;
    }
    (void) Tcl_GetStringFromObj(obj, &length);
    if (length == 0) {
	return 0;
    }
    xc = Tk_AllocColorFromObj(NULL, tkwin, obj);
    if (xc == NULL) {
	return 0;
    }
    *colorPtr = TkWaylandXColorToColor(xc);
    Tk_FreeColorFromObj(tkwin, obj);
    return 1;
}

static int
GetInt(
    Tk_Window tkwin,
    Tcl_Obj *obj,
    int dflt)
{
    int value = dflt;

    if (obj != NULL) {
	Tk_GetPixelsFromObj(NULL, tkwin, obj, &value);
    }
    return value;
}

/*
 *----------------------------------------------------------------------
 * Modern.border --
 *----------------------------------------------------------------------
 */

typedef struct {
    Tcl_Obj *backgroundObj;
    Tcl_Obj *borderColorObj;
    Tcl_Obj *borderWidthObj;
    Tcl_Obj *radiusObj;
    Tcl_Obj *focusColorObj;
    Tcl_Obj *focusWidthObj;
    Tcl_Obj *focusGapObj;
    Tcl_Obj *surroundObj;
} RoundBorder;

static const Ttk_ElementOptionSpec RoundBorderOptions[] = {
    { "-background", TK_OPTION_COLOR,
	offsetof(RoundBorder, backgroundObj), "#fdfcf8" },
    { "-bordercolor", TK_OPTION_COLOR,
	offsetof(RoundBorder, borderColorObj), "#88857f" },
    { "-borderwidth", TK_OPTION_PIXELS,
	offsetof(RoundBorder, borderWidthObj), "1" },
    { "-radius", TK_OPTION_PIXELS,
	offsetof(RoundBorder, radiusObj), "6" },
    { "-ringcolor", TK_OPTION_STRING,
	offsetof(RoundBorder, focusColorObj), "" },
    { "-ringwidth", TK_OPTION_PIXELS,
	offsetof(RoundBorder, focusWidthObj), "2" },
    { "-ringgap", TK_OPTION_PIXELS,
	offsetof(RoundBorder, focusGapObj), "1" },
    { "-surroundcolor", TK_OPTION_STRING,
	offsetof(RoundBorder, surroundObj), "" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 * A field (of an entry, a combobox, a spin box, or a tree view) is the
 * same element, with its fill from -fieldbackground.
 */

static const Ttk_ElementOptionSpec RoundFieldOptions[] = {
    { "-fieldbackground", TK_OPTION_COLOR,
	offsetof(RoundBorder, backgroundObj), "#fdfcf8" },
    { "-bordercolor", TK_OPTION_COLOR,
	offsetof(RoundBorder, borderColorObj), "#88857f" },
    { "-borderwidth", TK_OPTION_PIXELS,
	offsetof(RoundBorder, borderWidthObj), "1" },
    { "-radius", TK_OPTION_PIXELS,
	offsetof(RoundBorder, radiusObj), "6" },
    { "-ringcolor", TK_OPTION_STRING,
	offsetof(RoundBorder, focusColorObj), "" },
    { "-ringwidth", TK_OPTION_PIXELS,
	offsetof(RoundBorder, focusWidthObj), "2" },
    { "-ringgap", TK_OPTION_PIXELS,
	offsetof(RoundBorder, focusGapObj), "1" },
    { "-surroundcolor", TK_OPTION_STRING,
	offsetof(RoundBorder, surroundObj), "" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 *----------------------------------------------------------------------
 * RoundBorderSize, RoundBorderDraw --
 *
 *	The size and the drawing of Modern.border and Modern.field: the
 *	padding holds the edge, the focus ring, and the gap between them.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	RoundBorderDraw draws on d with the renderer of the port.
 *----------------------------------------------------------------------
 */

static void
RoundBorderSize(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    TCL_UNUSED(Ttk_State),
    TCL_UNUSED(int *),
    TCL_UNUSED(int *),
    Ttk_Padding *paddingPtr)
{
    RoundBorder *e = (RoundBorder *) elementRecord;
    int pad = GetInt(tkwin, e->borderWidthObj, 1)
	    + GetInt(tkwin, e->focusWidthObj, 2)
	    + GetInt(tkwin, e->focusGapObj, 1);

    *paddingPtr = Ttk_UniformPadding((short) pad);
}

static void
RoundBorderDraw(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    Drawable d,
    Ttk_Box b,
    TCL_UNUSED(Ttk_State))
{
    RoundBorder *e = (RoundBorder *) elementRecord;
    TkWaylandDrawingContext dc;
    TkWlColor fill, edge, ring;
    int bw = GetInt(tkwin, e->borderWidthObj, 1);
    int fw = GetInt(tkwin, e->focusWidthObj, 2);
    int gap = GetInt(tkwin, e->focusGapObj, 1);
    float r = (float) GetInt(tkwin, e->radiusObj, 6);
    float x, y, w, h, out = (float) (fw + gap);

    if (TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }

    /*
     * The parcel outside the round edge (the corners and the room of the
     * ring) has the color of what is around the widget: -surroundcolor.
     */
    if (GetColor(tkwin, e->surroundObj, &fill)) {
	TkWlRBeginPath(dc.r);
	TkWlRRect(dc.r, (float) b.x, (float) b.y, (float) b.width,
		(float) b.height);
	TkWlRFillColor(dc.r, fill);
	TkWlRFill(dc.r);
    }
    x = b.x + out;
    y = b.y + out;
    w = b.width - 2 * out;
    h = b.height - 2 * out;
    if (w > 0 && h > 0) {
	if (r > w / 2) r = w / 2;
	if (r > h / 2) r = h / 2;
	if (GetColor(tkwin, e->backgroundObj, &fill)) {
	    TkWlRBeginPath(dc.r);
	    TkWlRRoundedRect(dc.r, x, y, w, h, r);
	    TkWlRFillColor(dc.r, fill);
	    TkWlRFill(dc.r);
	}
	if (bw > 0 && GetColor(tkwin, e->borderColorObj, &edge)) {
	    float half = bw / 2.0f;

	    TkWlRBeginPath(dc.r);
	    TkWlRRoundedRect(dc.r, x + half, y + half, w - bw, h - bw,
		    r > half ? r - half : 0);
	    TkWlRStrokeWidth(dc.r, (float) bw);
	    TkWlRStrokeColor(dc.r, edge);
	    TkWlRStroke(dc.r);
	}
	if (fw > 0 && GetColor(tkwin, e->focusColorObj, &ring)) {
	    float c = fw / 2.0f;

	    TkWlRBeginPath(dc.r);
	    TkWlRRoundedRect(dc.r, b.x + c, b.y + c, b.width - fw,
		    b.height - fw, r + out - c);
	    TkWlRStrokeWidth(dc.r, (float) fw);
	    TkWlRStrokeColor(dc.r, ring);
	    TkWlRStroke(dc.r);
	}
    }
    TkWaylandEndDraw(&dc);
}

static const Ttk_ElementSpec RoundBorderSpec = {
    TK_STYLE_VERSION_2,
    sizeof(RoundBorder),
    RoundBorderOptions,
    RoundBorderSize,
    RoundBorderDraw
};

/*
 *----------------------------------------------------------------------
 * ClientSize --
 *
 *	The size of Notebook.client: the padding of RoundBorderSize, and
 *	the room of the round corners.  The pane of a tab is a window with
 *	square corners in the padding of the client.  Each corner of that
 *	window stays outside the round edge: the edge is at 0.3 of the
 *	radius from the corner of the box, on the diagonal.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	None.
 *----------------------------------------------------------------------
 */

static void
ClientSize(
    void *clientData,
    void *elementRecord,
    Tk_Window tkwin,
    Ttk_State state,
    int *widthPtr,
    int *heightPtr,
    Ttk_Padding *paddingPtr)
{
    RoundBorder *e = (RoundBorder *) elementRecord;
    int r = GetInt(tkwin, e->radiusObj, 6);

    RoundBorderSize(clientData, elementRecord, tkwin, state, widthPtr,
	    heightPtr, paddingPtr);
    *paddingPtr = Ttk_AddPadding(*paddingPtr,
	    Ttk_UniformPadding((short) ((r * 3 + 9) / 10)));
}

static const Ttk_ElementSpec ClientSpec = {
    TK_STYLE_VERSION_2,
    sizeof(RoundBorder),
    RoundBorderOptions,
    ClientSize,
    RoundBorderDraw
};

/*
 * Notebook.tab draws nothing: the tabs sit on the background, and the
 * selected tab has Modern.underline.  The tab of "clam" fills its box,
 * which covers the top edge and the round corners of the pane.
 */

static const Ttk_ElementOptionSpec NoFillOptions[] = {
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

static const Ttk_ElementSpec NoFillSpec = {
    TK_STYLE_VERSION_2,
    sizeof(NullElement),
    NoFillOptions,
    TtkNullElementSize,
    TtkNullElementDraw
};

static const Ttk_ElementSpec RoundFieldSpec = {
    TK_STYLE_VERSION_2,
    sizeof(RoundBorder),
    RoundFieldOptions,
    RoundBorderSize,
    RoundBorderDraw
};

/*
 *----------------------------------------------------------------------
 * Toolbutton.border --
 *
 *	A check or a radio button of the style Toolbutton is a segment of a
 *	segmented control.  Buttons of the same class and style that touch
 *	in a row, with the same top and height, make one round group with a
 *	light edge: each one draws its part of the group, and the box of
 *	the group reaches past the sides that have a neighbor, so that only
 *	the two ends are round.  -background fills the parcel and
 *	-fieldbackground the group.  -fillcolor fills the segment inside the
 *	edge, inset by SEGMENT_INSET, with corners that follow the corners
 *	of the group: the style maps it to the accent color when selected.
 *	A thin line divides two segments when neither one is selected.  When
 *	a segment of the group shows the focus ring (-ringcolor set: the
 *	states focus and user1), the ring goes round the whole group, in
 *	-focuscolor for the other segments.  A segment has no ring of its
 *	own.  A push button of the style draws only the parcel and the inset
 *	fill.
 *----------------------------------------------------------------------
 */

#define SEGMENT_INSET	2	/* The space between the edge of the group
				 * and the fill of a segment. */
#define SEGMENT_REACH	12	/* How far the box of the group reaches past
				 * a side with a neighbor. */
#define SEGMENT_PAD	4	/* More space round the label of a segment,
				 * on top of the -padding of the style. */
#define DIVIDER_MARGIN	6	/* The space above and below a divider. */

typedef struct {
    Tcl_Obj *backgroundObj;
    Tcl_Obj *fillObj;
    Tcl_Obj *fieldObj;
    Tcl_Obj *borderColorObj;
    Tcl_Obj *radiusObj;
    Tcl_Obj *focusColorObj;
    Tcl_Obj *focusWidthObj;
    Tcl_Obj *groupRingObj;
} Segment;

static const Ttk_ElementOptionSpec SegmentOptions[] = {
    { "-background", TK_OPTION_STRING,
	offsetof(Segment, backgroundObj), "" },
    { "-fillcolor", TK_OPTION_STRING,
	offsetof(Segment, fillObj), "" },
    { "-fieldbackground", TK_OPTION_STRING,
	offsetof(Segment, fieldObj), "" },
    { "-bordercolor", TK_OPTION_STRING,
	offsetof(Segment, borderColorObj), "" },
    { "-radius", TK_OPTION_PIXELS,
	offsetof(Segment, radiusObj), "6" },
    { "-ringcolor", TK_OPTION_STRING,
	offsetof(Segment, focusColorObj), "" },
    { "-ringwidth", TK_OPTION_PIXELS,
	offsetof(Segment, focusWidthObj), "2" },
    { "-focuscolor", TK_OPTION_STRING,
	offsetof(Segment, groupRingObj), "" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 *----------------------------------------------------------------------
 * IsSegment, SegmentNeighbor --
 *
 *	IsSegment tells if a window is a ttk check or radio button, the
 *	kind of button that makes a segmented control.  SegmentNeighbor
 *	finds the mapped sibling of the same class and style that touches
 *	the window on the left (SIDE < 0) or on the right (SIDE > 0), with
 *	the same top and height.
 *
 * Results:
 *	IsSegment gives 1 or 0.  SegmentNeighbor gives the record of the
 *	widget of the neighbor, or NULL.
 *
 * Side effects:
 *	None.
 *----------------------------------------------------------------------
 */

static int
IsSegment(
    Tk_Window tkwin)
{
    const char *cls = Tk_Class(tkwin);

    return ((TkWindow *) tkwin)->instanceData != NULL && cls != NULL
	    && (strcmp(cls, "TCheckbutton") == 0
	    || strcmp(cls, "TRadiobutton") == 0);
}

static WidgetCore *
SegmentNeighbor(
    Tk_Window tkwin,
    int side)
{
    TkWindow *winPtr = (TkWindow *) tkwin;
    WidgetCore *core = (WidgetCore *) winPtr->instanceData;
    const char *style;
    TkWindow *sib;

    if (winPtr->parentPtr == NULL || !IsSegment(tkwin)) {
	return NULL;
    }
    style = core->styleObj ? Tcl_GetString(core->styleObj) : "";
    for (sib = winPtr->parentPtr->childList; sib != NULL;
	    sib = sib->nextPtr) {
	WidgetCore *other;

	if (sib == winPtr || !Tk_IsMapped(sib)
		|| sib->classProcsPtr != winPtr->classProcsPtr
		|| Tk_Class(sib) != Tk_Class(tkwin)
		|| sib->instanceData == NULL
		|| sib->changes.y != winPtr->changes.y
		|| sib->changes.height != winPtr->changes.height) {
	    continue;
	}
	other = (WidgetCore *) sib->instanceData;
	if (strcmp(other->styleObj ? Tcl_GetString(other->styleObj) : "",
		style) != 0) {
	    continue;
	}
	if ((side < 0 && sib->changes.x + sib->changes.width
		== winPtr->changes.x)
		|| (side > 0 && sib->changes.x
		== winPtr->changes.x + winPtr->changes.width)) {
	    return other;
	}
    }
    return NULL;
}

/*
 *----------------------------------------------------------------------
 * SegmentGroupFocus --
 *
 *	Tells if another segment of the group of TKWIN shows the focus ring:
 *	it has the states focus and user1, the rule of the focus ring of the
 *	theme (FocusVisible in modernTheme.tcl).
 *
 * Results:
 *	1 or 0.
 *
 * Side effects:
 *	None.
 *----------------------------------------------------------------------
 */

#define RING_STATES (TTK_STATE_FOCUS | TTK_STATE_USER1)

static int
SegmentGroupFocus(
    Tk_Window tkwin)
{
    int side;

    for (side = -1; side <= 1; side += 2) {
	WidgetCore *other = SegmentNeighbor(tkwin, side);
	int n = 0;

	/* The limit stops the walk in a ring of windows. */
	while (other != NULL && n++ < 64) {
	    if ((other->state & RING_STATES) == RING_STATES) {
		return 1;
	    }
	    other = SegmentNeighbor(other->tkwin, side);
	}
    }
    return 0;
}

/*
 *----------------------------------------------------------------------
 * SegmentNoteState, SegmentGone --
 *
 *	The divider between two segments depends on the state of both, but
 *	ttk redraws only the widget whose state changed.  The same is true
 *	of the focus ring of the group.  SegmentNoteState keeps the selected
 *	state and the ring of the last draw of each segment (STATE), and
 *	redraws the neighbors when it changes.  SegmentGone forgets a
 *	segment when its window is destroyed.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Can schedule a redraw of LEFTPTR and RIGHTPTR.
 *----------------------------------------------------------------------
 */

typedef struct {
    int initialized;
    Tcl_HashTable segments;	/* Tk_Window -> the state of the last
				 * draw. */
} ThreadSpecificData;
static Tcl_ThreadDataKey dataKey;

static void
SegmentGone(
    void *clientData,
    XEvent *eventPtr)
{
    Tk_Window tkwin = (Tk_Window) clientData;
    ThreadSpecificData *tsdPtr = (ThreadSpecificData *)
	    Tcl_GetThreadData(&dataKey, sizeof(ThreadSpecificData));
    Tcl_HashEntry *hPtr;

    if (eventPtr->type != DestroyNotify || !tsdPtr->initialized) {
	return;
    }
    hPtr = Tcl_FindHashEntry(&tsdPtr->segments, (char *) tkwin);
    if (hPtr != NULL) {
	Tcl_DeleteHashEntry(hPtr);
    }
    Tk_DeleteEventHandler(tkwin, StructureNotifyMask, SegmentGone, tkwin);
}

static void
SegmentNoteState(
    Tk_Window tkwin,
    int selected,			/* The state: bit 0 selected, bit 1
					 * the ring of the group. */
    WidgetCore *leftPtr,
    WidgetCore *rightPtr)
{
    ThreadSpecificData *tsdPtr = (ThreadSpecificData *)
	    Tcl_GetThreadData(&dataKey, sizeof(ThreadSpecificData));
    Tcl_HashEntry *hPtr;
    int isNew;

    if (!tsdPtr->initialized) {
	Tcl_InitHashTable(&tsdPtr->segments, TCL_ONE_WORD_KEYS);
	tsdPtr->initialized = 1;
    }
    hPtr = Tcl_CreateHashEntry(&tsdPtr->segments, (char *) tkwin, &isNew);
    if (isNew) {
	Tk_CreateEventHandler(tkwin, StructureNotifyMask, SegmentGone, tkwin);
    } else if (PTR2INT(Tcl_GetHashValue(hPtr)) == selected) {
	return;
    }
    Tcl_SetHashValue(hPtr, INT2PTR(selected));
    if (!isNew) {
	if (leftPtr != NULL) {
	    TtkRedisplayWidget(leftPtr);
	}
	if (rightPtr != NULL) {
	    TtkRedisplayWidget(rightPtr);
	}
    }
}

static void
SegmentSize(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    TCL_UNUSED(Ttk_State),
    TCL_UNUSED(int *),
    TCL_UNUSED(int *),
    Ttk_Padding *paddingPtr)
{
    Segment *e = (Segment *) elementRecord;
    int pad = GetInt(tkwin, e->focusWidthObj, 2);

    if (IsSegment(tkwin)) {
	pad += SEGMENT_PAD;
    }
    *paddingPtr = Ttk_UniformPadding((short) pad);
}

static void
SegmentDraw(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    Drawable d,
    Ttk_Box b,
    Ttk_State state)
{
    Segment *e = (Segment *) elementRecord;
    TkWaylandDrawingContext dc;
    TkWlColor fill, edge, ring;
    WidgetCore *leftPtr = SegmentNeighbor(tkwin, -1);
    WidgetCore *rightPtr = SegmentNeighbor(tkwin, 1);
    int segment = IsSegment(tkwin);
    float in = (float) GetInt(tkwin, e->focusWidthObj, 2);
    float r = (float) GetInt(tkwin, e->radiusObj, 6);
    float gx, gw, gy = b.y + in, gh = b.height - 2 * in;
    float sx0, sx1, sy, rs;
    int ownRing = GetColor(tkwin, e->focusColorObj, &ring);
    int groupRing = 0;

    if (segment) {
	groupRing = ownRing || SegmentGroupFocus(tkwin);
	SegmentNoteState(tkwin, ((state & TTK_STATE_SELECTED) != 0)
		| (groupRing << 1), leftPtr, rightPtr);
	if (groupRing && !ownRing) {
	    ownRing = GetColor(tkwin, e->groupRingObj, &ring);
	}
    }
    if (gh <= 0 || TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    gx = leftPtr ? b.x - SEGMENT_REACH : b.x + in;
    gw = (rightPtr ? b.x + b.width + SEGMENT_REACH : b.x + b.width - in)
	    - gx;
    if (r > gh / 2) r = gh / 2;
    if (GetColor(tkwin, e->backgroundObj, &fill)) {
	TkWlRBeginPath(dc.r);
	TkWlRRect(dc.r, (float) b.x, (float) b.y, (float) b.width,
		(float) b.height);
	TkWlRFillColor(dc.r, fill);
	TkWlRFill(dc.r);
    }
    if (segment && GetColor(tkwin, e->fieldObj, &fill)) {
	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, gx, gy, gw, gh, r);
	TkWlRFillColor(dc.r, fill);
	TkWlRFill(dc.r);
    }
    if (segment && GetColor(tkwin, e->borderColorObj, &edge)) {
	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, gx + 0.5f, gy + 0.5f, gw - 1, gh - 1,
		r > 0.5f ? r - 0.5f : 0);
	TkWlRStrokeWidth(dc.r, 1.0f);
	TkWlRStrokeColor(dc.r, edge);
	TkWlRStroke(dc.r);
	if (leftPtr && !(state & TTK_STATE_SELECTED)
		&& !(leftPtr->state & TTK_STATE_SELECTED)
		&& gh > 2 * DIVIDER_MARGIN) {
	    TkWlRBeginPath(dc.r);
	    TkWlRRect(dc.r, (float) b.x, gy + DIVIDER_MARGIN, 1.0f,
		    gh - 2 * DIVIDER_MARGIN);
	    TkWlRFillColor(dc.r, edge);
	    TkWlRFill(dc.r);
	}
    }

    /*
     * The fill of the segment, inside the edge of the group.  Its corners
     * follow the corners of the group.
     */
    sx0 = (leftPtr ? b.x : b.x + in) + SEGMENT_INSET;
    sx1 = (rightPtr ? b.x + b.width : b.x + b.width - in) - SEGMENT_INSET;
    sy = gy + SEGMENT_INSET;
    rs = r > SEGMENT_INSET ? r - SEGMENT_INSET : 0;
    if (sx1 > sx0 && gh > 2 * SEGMENT_INSET
	    && GetColor(tkwin, e->fillObj, &fill)) {
	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, sx0, sy, sx1 - sx0, gh - 2 * SEGMENT_INSET,
		rs);
	TkWlRFillColor(dc.r, fill);
	TkWlRFill(dc.r);
    }
    if (ownRing) {
	float c = in / 2.0f;

	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, (leftPtr ? gx : b.x) + c, b.y + c,
		(rightPtr ? gx + gw : b.x + b.width) - (leftPtr ? gx : b.x)
		- in, b.height - in, r + c);
	TkWlRStrokeWidth(dc.r, in);
	TkWlRStrokeColor(dc.r, ring);
	TkWlRStroke(dc.r);
    }
    TkWaylandEndDraw(&dc);
}

static const Ttk_ElementSpec SegmentSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Segment),
    SegmentOptions,
    SegmentSize,
    SegmentDraw
};

/*
 *----------------------------------------------------------------------
 * Checkbutton.indicator, Radiobutton.indicator, Switch.indicator --
 *
 *	The client data is the shape: 0 a box, 1 a circle, 2 a switch.  The
 *	element always keeps the space of the focus ring round the shape, so
 *	that the layout does not move when the ring shows.
 *----------------------------------------------------------------------
 */

#define INDICATOR_BOX		0
#define INDICATOR_CIRCLE	1
#define INDICATOR_SWITCH	2

typedef struct {
    Tcl_Obj *sizeObj;
    Tcl_Obj *marginObj;
    Tcl_Obj *backgroundObj;
    Tcl_Obj *borderColorObj;
    Tcl_Obj *selectColorObj;
    Tcl_Obj *markColorObj;
    Tcl_Obj *ringColorObj;
    Tcl_Obj *ringWidthObj;
    Tcl_Obj *ringGapObj;
} Indicator;

static const Ttk_ElementOptionSpec IndicatorOptions[] = {
    { "-indicatorsize", TK_OPTION_PIXELS,
	offsetof(Indicator, sizeObj), "16" },
    { "-indicatormargin", TK_OPTION_STRING,
	offsetof(Indicator, marginObj), "0 0 8 0" },
    { "-indicatorbackground", TK_OPTION_COLOR,
	offsetof(Indicator, backgroundObj), "#fdfcf8" },
    { "-bordercolor", TK_OPTION_COLOR,
	offsetof(Indicator, borderColorObj), "#88857f" },
    { "-indicatorcolor", TK_OPTION_COLOR,
	offsetof(Indicator, selectColorObj), "#397b91" },
    { "-indicatorforeground", TK_OPTION_COLOR,
	offsetof(Indicator, markColorObj), "#fffdfa" },
    { "-ringcolor", TK_OPTION_STRING,
	offsetof(Indicator, ringColorObj), "" },
    { "-ringwidth", TK_OPTION_PIXELS,
	offsetof(Indicator, ringWidthObj), "2" },
    { "-ringgap", TK_OPTION_PIXELS,
	offsetof(Indicator, ringGapObj), "1" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 *----------------------------------------------------------------------
 * IndicatorSize, IndicatorDraw --
 *
 *	The size and the drawing of the box of a check button and of the
 *	circle of a radio button (clientData 1).
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	IndicatorDraw draws on d with the renderer of the port.
 *----------------------------------------------------------------------
 */

static void
IndicatorSize(
    void *clientData,
    void *elementRecord,
    Tk_Window tkwin,
    TCL_UNUSED(Ttk_State),
    int *widthPtr,
    int *heightPtr,
    TCL_UNUSED(Ttk_Padding *))
{
    Indicator *e = (Indicator *) elementRecord;
    Ttk_Padding margin;
    int size = GetInt(tkwin, e->sizeObj, 16);
    int width = PTR2INT(clientData) == INDICATOR_SWITCH ? size * 7 / 4 : size;
    int ring = GetInt(tkwin, e->ringWidthObj, 2)
	    + GetInt(tkwin, e->ringGapObj, 1);

    Ttk_GetPaddingFromObj(NULL, tkwin, e->marginObj, &margin);
    *widthPtr = width + 2 * ring + Ttk_PaddingWidth(margin);
    *heightPtr = size + 2 * ring + Ttk_PaddingHeight(margin);
}

static void
IndicatorDraw(
    void *clientData,
    void *elementRecord,
    Tk_Window tkwin,
    Drawable d,
    Ttk_Box b,
    Ttk_State state)
{
    Indicator *e = (Indicator *) elementRecord;
    int shape = PTR2INT(clientData);
    int isRadio = (shape == INDICATOR_CIRCLE);
    TkWaylandDrawingContext dc;
    TkWlColor bg, edge, sel, mark, ring;
    Ttk_Padding margin;
    int size = GetInt(tkwin, e->sizeObj, 16);
    int on = (state & (TTK_STATE_SELECTED | TTK_STATE_ALTERNATE)) != 0;
    int rw = GetInt(tkwin, e->ringWidthObj, 2);
    int rg = GetInt(tkwin, e->ringGapObj, 1);
    float x, y, s = (float) size;
    float sw = shape == INDICATOR_SWITCH ? (float) (size * 7 / 4) : s;

    Ttk_GetPaddingFromObj(NULL, tkwin, e->marginObj, &margin);
    b = Ttk_PadBox(b, margin);
    x = (float) (b.x + rw + rg);
    y = (float) (b.y + (b.height - size) / 2);
    if (TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    if (on && GetColor(tkwin, e->selectColorObj, &sel)) {
	bg = sel;
	edge = sel;
    } else {
	if (!GetColor(tkwin, e->backgroundObj, &bg)) {
	    bg = TkWlRGB(255, 255, 255);
	}
	if (!GetColor(tkwin, e->borderColorObj, &edge)) {
	    edge = TkWlRGB(199, 199, 204);
	}
    }
    if (GetColor(tkwin, e->ringColorObj, &ring)) {
	float o = (float) rg + rw / 2.0f;

	TkWlRBeginPath(dc.r);
	if (isRadio) {
	    TkWlRCircle(dc.r, x + s / 2, y + s / 2, s / 2 + o);
	} else {
	    TkWlRRoundedRect(dc.r, x - o, y - o, sw + 2 * o, s + 2 * o,
		    shape == INDICATOR_SWITCH ? s / 2 + o : 3.5f + o);
	}
	TkWlRStrokeWidth(dc.r, (float) rw);
	TkWlRStrokeColor(dc.r, ring);
	TkWlRStroke(dc.r);
    }
    if (shape == INDICATOR_SWITCH) {
	/*
	 * The track, and the knob: the mark color on the accent track at
	 * the right when selected, the edge color at the left when not.
	 */
	float k = s - 6, kx = on ? x + sw - 3 - k : x + 3;

	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, x + 0.5f, y + 0.5f, sw - 1, s - 1,
		(s - 1) / 2);
	TkWlRFillColor(dc.r, bg);
	TkWlRFill(dc.r);
	TkWlRStrokeWidth(dc.r, 1.0f);
	TkWlRStrokeColor(dc.r, edge);
	TkWlRStroke(dc.r);
	if (!on || !GetColor(tkwin, e->markColorObj, &mark)) {
	    mark = edge;
	}
	TkWlRBeginPath(dc.r);
	TkWlRCircle(dc.r, kx + k / 2, y + s / 2, k / 2);
	TkWlRFillColor(dc.r, mark);
	TkWlRFill(dc.r);
	TkWaylandEndDraw(&dc);
	return;
    }
    TkWlRBeginPath(dc.r);
    if (isRadio) {
	TkWlRCircle(dc.r, x + s / 2, y + s / 2, s / 2 - 0.5f);
    } else {
	TkWlRRoundedRect(dc.r, x + 0.5f, y + 0.5f, s - 1, s - 1, 3.5f);
    }
    TkWlRFillColor(dc.r, bg);
    TkWlRFill(dc.r);
    TkWlRStrokeWidth(dc.r, 1.0f);
    TkWlRStrokeColor(dc.r, edge);
    TkWlRStroke(dc.r);
    if (on && GetColor(tkwin, e->markColorObj, &mark)) {
	TkWlRBeginPath(dc.r);
	if (isRadio) {
	    TkWlRCircle(dc.r, x + s / 2, y + s / 2, s / 5);
	    TkWlRFillColor(dc.r, mark);
	    TkWlRFill(dc.r);
	} else {
	    if (state & TTK_STATE_ALTERNATE) {
		TkWlRMoveTo(dc.r, x + s * 0.28f, y + s / 2);
		TkWlRLineTo(dc.r, x + s * 0.72f, y + s / 2);
	    } else {
		TkWlRMoveTo(dc.r, x + s * 0.25f, y + s * 0.52f);
		TkWlRLineTo(dc.r, x + s * 0.43f, y + s * 0.70f);
		TkWlRLineTo(dc.r, x + s * 0.76f, y + s * 0.32f);
	    }
	    TkWlRLineCap(dc.r, TKWL_ROUND);
	    TkWlRLineJoin(dc.r, TKWL_ROUND);
	    TkWlRStrokeWidth(dc.r, 2.0f);
	    TkWlRStrokeColor(dc.r, mark);
	    TkWlRStroke(dc.r);
	    TkWlRLineCap(dc.r, TKWL_BUTT);
	    TkWlRLineJoin(dc.r, TKWL_MITER);
	}
    }
    TkWaylandEndDraw(&dc);
}

static const Ttk_ElementSpec IndicatorSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Indicator),
    IndicatorOptions,
    IndicatorSize,
    IndicatorDraw
};

/*
 *----------------------------------------------------------------------
 * Modern.pill --
 *----------------------------------------------------------------------
 */

typedef struct {
    Tcl_Obj *backgroundObj;
    Tcl_Obj *borderColorObj;
    Tcl_Obj *insetObj;
    Tcl_Obj *widthObj;
    Tcl_Obj *heightObj;
    Tcl_Obj *thicknessObj;
    Tcl_Obj *surroundObj;
} Pill;

static const Ttk_ElementOptionSpec PillOptions[] = {
    { "-background", TK_OPTION_STRING,
	offsetof(Pill, backgroundObj), "#88857f" },
    { "-bordercolor", TK_OPTION_STRING,
	offsetof(Pill, borderColorObj), "" },
    { "-inset", TK_OPTION_PIXELS,
	offsetof(Pill, insetObj), "0" },
    { "-width", TK_OPTION_PIXELS,
	offsetof(Pill, widthObj), "0" },
    { "-height", TK_OPTION_PIXELS,
	offsetof(Pill, heightObj), "0" },
    { "-thickness", TK_OPTION_PIXELS,
	offsetof(Pill, thicknessObj), "0" },
    { "-pillsurround", TK_OPTION_STRING,
	offsetof(Pill, surroundObj), "" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 * A trough is the same element, with its options from -troughcolor and
 * the other names of a trough, so that it differs from the thumb or the
 * slider in it.
 */

static const Ttk_ElementOptionSpec TroughOptions[] = {
    { "-troughcolor", TK_OPTION_STRING,
	offsetof(Pill, backgroundObj), "" },
    { "-troughbordercolor", TK_OPTION_STRING,
	offsetof(Pill, borderColorObj), "" },
    { "-troughinset", TK_OPTION_PIXELS,
	offsetof(Pill, insetObj), "0" },
    { "-troughwidth", TK_OPTION_PIXELS,
	offsetof(Pill, widthObj), "0" },
    { "-troughheight", TK_OPTION_PIXELS,
	offsetof(Pill, heightObj), "0" },
    { "-troughthickness", TK_OPTION_PIXELS,
	offsetof(Pill, thicknessObj), "0" },
    { "-troughsurround", TK_OPTION_STRING,
	offsetof(Pill, surroundObj), "" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 * A slider (of a scale) is the same element too, with -slidercolor and
 * -sliderbordercolor, so that its fill differs from the background of
 * the scale, and with the size from -sliderlength and -sliderthickness.
 */

static const Ttk_ElementOptionSpec SliderOptions[] = {
    { "-slidercolor", TK_OPTION_STRING,
	offsetof(Pill, backgroundObj), "#fffefc" },
    { "-sliderbordercolor", TK_OPTION_STRING,
	offsetof(Pill, borderColorObj), "#88857f" },
    { "-sliderinset", TK_OPTION_PIXELS,
	offsetof(Pill, insetObj), "0" },
    { "-sliderlength", TK_OPTION_PIXELS,
	offsetof(Pill, widthObj), "16" },
    { "-sliderthickness", TK_OPTION_PIXELS,
	offsetof(Pill, heightObj), "16" },
    { "-sliderpill", TK_OPTION_PIXELS,
	offsetof(Pill, thicknessObj), "0" },
    { "-pillsurround", TK_OPTION_STRING,
	offsetof(Pill, surroundObj), "" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 *----------------------------------------------------------------------
 * PillSize, PillDraw --
 *
 *	The size and the drawing of Modern.pill, Modern.trough, and the
 *	slider of a scale: a fill with round ends.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	PillDraw draws on d with the renderer of the port.
 *----------------------------------------------------------------------
 */

static void
PillSize(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    TCL_UNUSED(Ttk_State),
    int *widthPtr,
    int *heightPtr,
    TCL_UNUSED(Ttk_Padding *))
{
    Pill *e = (Pill *) elementRecord;
    int thick = GetInt(tkwin, e->thicknessObj, 0);

    *widthPtr = GetInt(tkwin, e->widthObj, 0);
    *heightPtr = GetInt(tkwin, e->heightObj, 0);
    if (*widthPtr < thick) {
	*widthPtr = thick;
    }
    if (*heightPtr < thick) {
	*heightPtr = thick;
    }
}

static void
PillDraw(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    Drawable d,
    Ttk_Box b,
    TCL_UNUSED(Ttk_State))
{
    Pill *e = (Pill *) elementRecord;
    TkWaylandDrawingContext dc;
    TkWlColor fill, edge;
    int inset = GetInt(tkwin, e->insetObj, 0);
    int thick = GetInt(tkwin, e->thicknessObj, 0);
    float x, y, w, h, r;
    int haveFill = GetColor(tkwin, e->backgroundObj, &fill);
    int haveEdge = GetColor(tkwin, e->borderColorObj, &edge);
    TkWlColor around;

    /*
     * The parcel outside the round ends has the color of what is around
     * the widget (-troughsurround), not the background of the window: a
     * ttk::progressbar has the color of its bar as its background.  The
     * fill goes one pixel past the parcel: at a fractional scale, the last
     * device pixel of the window is only partly in the parcel.
     */
    if (GetColor(tkwin, e->surroundObj, &around)
	    && TkWaylandBeginDraw(d, NULL, &dc) == TCL_OK) {
	TkWlRBeginPath(dc.r);
	TkWlRRect(dc.r, (float) b.x - 1, (float) b.y - 1,
		(float) b.width + 2, (float) b.height + 2);
	TkWlRFillColor(dc.r, around);
	TkWlRFill(dc.r);
	TkWaylandEndDraw(&dc);
    }
    if (!haveFill && !haveEdge) {
	return;
    }
    x = b.x + inset;
    y = b.y + inset;
    w = b.width - 2 * inset;
    h = b.height - 2 * inset;

    /*
     * With -thickness, the pill is a line of that thickness along the
     * long side of the parcel, in its middle: the trough of a scale.
     */
    if (thick > 0) {
	if (w >= h && h > thick) {
	    y += (h - thick) / 2;
	    h = (float) thick;
	} else if (h > w && w > thick) {
	    x += (w - thick) / 2;
	    w = (float) thick;
	}
    }
    if (w <= 0 || h <= 0) {
	return;
    }
    r = (w < h ? w : h) / 2;
    if (TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    TkWlRBeginPath(dc.r);
    TkWlRRoundedRect(dc.r, x, y, w, h, r);
    if (haveFill) {
	TkWlRFillColor(dc.r, fill);
	TkWlRFill(dc.r);
    }
    if (haveEdge && w > 1 && h > 1) {
	TkWlRBeginPath(dc.r);
	TkWlRRoundedRect(dc.r, x + 0.5f, y + 0.5f, w - 1, h - 1, r - 0.5f);
	TkWlRStrokeWidth(dc.r, 1.0f);
	TkWlRStrokeColor(dc.r, edge);
	TkWlRStroke(dc.r);
    }
    TkWaylandEndDraw(&dc);
}

static const Ttk_ElementSpec PillSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Pill),
    PillOptions,
    PillSize,
    PillDraw
};

static const Ttk_ElementSpec SliderSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Pill),
    SliderOptions,
    PillSize,
    PillDraw
};

static const Ttk_ElementSpec TroughSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Pill),
    TroughOptions,
    PillSize,
    PillDraw
};

/*
 *----------------------------------------------------------------------
 * Modern.underline --
 *----------------------------------------------------------------------
 */

typedef struct {
    Tcl_Obj *colorObj;
    Tcl_Obj *heightObj;
} Underline;

static const Ttk_ElementOptionSpec UnderlineOptions[] = {
    { "-underlinecolor", TK_OPTION_STRING,
	offsetof(Underline, colorObj), "" },
    { "-underlineheight", TK_OPTION_PIXELS,
	offsetof(Underline, heightObj), "2" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 *----------------------------------------------------------------------
 * UnderlineDraw --
 *
 *	Draws the bar of Modern.underline at the bottom of the parcel, on
 *	the top edge of the pane.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Draws on d with the renderer of the port.
 *----------------------------------------------------------------------
 */

static void
UnderlineDraw(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    Drawable d,
    Ttk_Box b,
    TCL_UNUSED(Ttk_State))
{
    Underline *e = (Underline *) elementRecord;
    TkWaylandDrawingContext dc;
    TkWlColor color;
    int h = GetInt(tkwin, e->heightObj, 2);

    if (h <= 0 || !GetColor(tkwin, e->colorObj, &color)
	    || TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    TkWlRBeginPath(dc.r);
    /*
     * The bar covers the top edge of the pane (1 pixel under the parcel),
     * so that the selected tab sits on the pane.
     */
    TkWlRRoundedRect(dc.r, b.x + 8.0f, (float) (b.y + b.height + 1 - h),
	    b.width - 16.0f, (float) h, h / 2.0f);
    TkWlRFillColor(dc.r, color);
    TkWlRFill(dc.r);
    TkWaylandEndDraw(&dc);
}

static const Ttk_ElementSpec UnderlineSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Underline),
    UnderlineOptions,
    TtkNullElementSize,
    UnderlineDraw
};

/*
 *----------------------------------------------------------------------
 * Modern.downchevron, Modern.upchevron --
 *
 *	A chevron with round ends in -arrowcolor, in the middle of the
 *	parcel: the arrow of a combobox, and the arrows of a spin box.
 *----------------------------------------------------------------------
 */

typedef struct {
    Tcl_Obj *colorObj;
    Tcl_Obj *sizeObj;
} Chevron;

static const Ttk_ElementOptionSpec ChevronOptions[] = {
    { "-arrowcolor", TK_OPTION_STRING,
	offsetof(Chevron, colorObj), "#6b6862" },
    { "-arrowsize", TK_OPTION_PIXELS,
	offsetof(Chevron, sizeObj), "16" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 *----------------------------------------------------------------------
 * ChevronSize, ChevronDraw --
 *
 *	The size and the drawing of a chevron: half as high as it is wide.
 *	clientData 1 points it up.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	ChevronDraw draws on d with the renderer of the port.
 *----------------------------------------------------------------------
 */

static void
ChevronSize(
    TCL_UNUSED(void *),
    void *elementRecord,
    Tk_Window tkwin,
    TCL_UNUSED(Ttk_State),
    int *widthPtr,
    int *heightPtr,
    TCL_UNUSED(Ttk_Padding *))
{
    Chevron *e = (Chevron *) elementRecord;
    int size = GetInt(tkwin, e->sizeObj, 16);

    *widthPtr = size;
    *heightPtr = size / 2;
}

static void
ChevronDraw(
    void *clientData,
    void *elementRecord,
    Tk_Window tkwin,
    Drawable d,
    Ttk_Box b,
    Ttk_State state)
{
    Chevron *e = (Chevron *) elementRecord;
    TkWaylandDrawingContext dc;
    TkWlColor color;
    float cx = b.x + b.width / 2.0f, cy = b.y + b.height / 2.0f;
    float dy = (clientData != NULL) ? -2.0f : 2.0f;

    if (!GetColor(tkwin, e->colorObj, &color)
	    || TkWaylandBeginDraw(d, NULL, &dc) != TCL_OK) {
	return;
    }
    if (state & TTK_STATE_DISABLED) {
	color.a *= 0.5f;
    }
    TkWlRBeginPath(dc.r);
    TkWlRMoveTo(dc.r, cx - 4.0f, cy - dy);
    TkWlRLineTo(dc.r, cx, cy + dy);
    TkWlRLineTo(dc.r, cx + 4.0f, cy - dy);
    TkWlRLineCap(dc.r, TKWL_ROUND);
    TkWlRLineJoin(dc.r, TKWL_ROUND);
    TkWlRStrokeWidth(dc.r, 1.5f);
    TkWlRStrokeColor(dc.r, color);
    TkWlRStroke(dc.r);
    TkWlRLineCap(dc.r, TKWL_BUTT);
    TkWlRLineJoin(dc.r, TKWL_MITER);
    TkWaylandEndDraw(&dc);
}

static const Ttk_ElementSpec ChevronSpec = {
    TK_STYLE_VERSION_2,
    sizeof(Chevron),
    ChevronOptions,
    ChevronSize,
    ChevronDraw
};

/*
 *----------------------------------------------------------------------
 * ReadValue --
 *
 *	Read the variant of a setting from a message of the portal.  A "u"
 *	is an integer, a "(ddd)" a list of three numbers.
 *
 * Results:
 *	1 and a new object in *valuePtrPtr, 1 and NULL for a variant of
 *	another type (skipped), or 0 for a message that is not valid.
 *
 * Side effects:
 *	Reads the variant from the message.
 *----------------------------------------------------------------------
 */

static int
ReadValue(
    sd_bus_message *m,
    Tcl_Obj **valuePtrPtr)
{
    const char *contents = NULL;
    char type;

    *valuePtrPtr = NULL;
    if (sd_bus_message_peek_type(m, &type, &contents) < 0 || type != 'v'
	    || contents == NULL) {
	return 0;
    }
    if (strcmp(contents, "u") == 0) {
	uint32_t u;

	if (sd_bus_message_read(m, "v", "u", &u) < 0) {
	    return 0;
	}
	*valuePtrPtr = Tcl_NewWideIntObj((Tcl_WideInt) u);
    } else if (strcmp(contents, "(ddd)") == 0) {
	double rgb[3];
	Tcl_Obj *list[3];

	if (sd_bus_message_read(m, "v", "(ddd)", &rgb[0], &rgb[1],
		&rgb[2]) < 0) {
	    return 0;
	}
	list[0] = Tcl_NewDoubleObj(rgb[0]);
	list[1] = Tcl_NewDoubleObj(rgb[1]);
	list[2] = Tcl_NewDoubleObj(rgb[2]);
	*valuePtrPtr = Tcl_NewListObj(3, list);
    } else if (sd_bus_message_skip(m, "v") < 0) {
	return 0;
    }
    return 1;
}

/*
 *----------------------------------------------------------------------
 * ReadAppearance --
 *
 *	Read the settings of the namespace org.freedesktop.appearance from
 *	the settings portal of the desktop (method ReadAll), with a timeout
 *	of one second.  Each known key goes into dictPtr: color-scheme,
 *	contrast, and reduced-motion as integers, accent-color as a list of
 *	three numbers from 0 to 1.  Other keys are skipped.
 *
 * Results:
 *	1 if the portal answered, else 0.
 *
 * Side effects:
 *	Opens and closes a connection to the session bus.
 *----------------------------------------------------------------------
 */

static int
ReadAppearance(
    Tcl_Obj *dictPtr)
{
    sd_bus *bus = NULL;
    sd_bus_message *reply = NULL;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    int ok = 0;

    if (sd_bus_open_user(&bus) < 0) {
	return 0;
    }
    sd_bus_set_method_call_timeout(bus, 1000000);
    if (sd_bus_call_method(bus, "org.freedesktop.portal.Desktop",
	    "/org/freedesktop/portal/desktop",
	    "org.freedesktop.portal.Settings", "ReadAll", &error, &reply,
	    "as", 1, "org.freedesktop.appearance") < 0) {
	goto done;
    }
    if (sd_bus_message_enter_container(reply, 'a', "{sa{sv}}") <= 0) {
	goto done;
    }
    while (sd_bus_message_enter_container(reply, 'e', "sa{sv}") > 0) {
	const char *ns;

	if (sd_bus_message_read(reply, "s", &ns) < 0
		|| sd_bus_message_enter_container(reply, 'a', "{sv}") <= 0) {
	    goto done;
	}
	while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
	    const char *key;
	    Tcl_Obj *valuePtr;

	    if (sd_bus_message_read(reply, "s", &key) < 0
		    || !ReadValue(reply, &valuePtr)) {
		goto done;
	    }
	    if (valuePtr != NULL) {
		Tcl_DictObjPut(NULL, dictPtr, Tcl_NewStringObj(key, -1),
			valuePtr);
	    }
	    sd_bus_message_exit_container(reply);
	}
	sd_bus_message_exit_container(reply);
	sd_bus_message_exit_container(reply);
    }
    ok = 1;

  done:
    sd_bus_error_free(&error);
    sd_bus_message_unref(reply);
    sd_bus_flush_close_unref(bus);
    return ok;
}

/*
 * The watch of an interpreter: a connection to the session bus with a
 * match for the signal SettingChanged of the portal, and the command that
 * gets each change of the namespace org.freedesktop.appearance.
 */

typedef struct {
    Tcl_Interp *interp;
    Tcl_Obj *cmdPtr;		/* The command prefix, or NULL. */
    sd_bus *bus;
    sd_bus_slot *slot;
    int fd;
} AppearanceWatch;

#define WATCH_KEY "tkWlAppearanceWatch"

typedef struct {
    Tcl_Interp *interp;
    Tcl_Obj *cmdPtr;		/* The command with the key and the value. */
} SettingCall;

static void		RunSettingCall(void *clientData);

/*
 *----------------------------------------------------------------------
 * SettingChanged, WatchBusProc --
 *
 *	SettingChanged gets the signal SettingChanged (namespace, key, and
 *	value) and, for a key of org.freedesktop.appearance, calls the
 *	command of the watch with the key and the value, as ReadAppearance
 *	gives them.  WatchBusProc runs when the bus has data and lets sd-bus
 *	dispatch it.
 *
 * Results:
 *	SettingChanged gives 0, as sd-bus wants.
 *
 * Side effects:
 *	The command runs at idle time at the global level.  An error of the
 *	command is a background error.
 *----------------------------------------------------------------------
 */

static int
SettingChanged(
    sd_bus_message *m,
    void *userdata,
    TCL_UNUSED(sd_bus_error *))
{
    AppearanceWatch *w = (AppearanceWatch *) userdata;
    const char *ns, *key;
    Tcl_Obj *valuePtr, *cmdPtr;
    Tcl_Interp *interp = w->interp;

    if (sd_bus_message_read(m, "ss", &ns, &key) < 0
	    || strcmp(ns, "org.freedesktop.appearance") != 0
	    || !ReadValue(m, &valuePtr) || valuePtr == NULL) {
	return 0;
    }
    if (w->cmdPtr == NULL) {
	Tcl_BounceRefCount(valuePtr);
	return 0;
    }
    cmdPtr = Tcl_DuplicateObj(w->cmdPtr);
    Tcl_IncrRefCount(cmdPtr);
    Tcl_ListObjAppendElement(NULL, cmdPtr, Tcl_NewStringObj(key, -1));
    Tcl_ListObjAppendElement(NULL, cmdPtr, valuePtr);
    {
	SettingCall *callPtr = (SettingCall *) ckalloc(sizeof(SettingCall));

	callPtr->interp = interp;
	callPtr->cmdPtr = cmdPtr;
	Tcl_Preserve(interp);
	Tcl_DoWhenIdle(RunSettingCall, callPtr);
    }
    return 0;
}

/*
 * The command runs at idle time, outside sd_bus_process, so that it can
 * stop the watch.
 */

static void
RunSettingCall(
    void *clientData)
{
    SettingCall *callPtr = (SettingCall *) clientData;
    Tcl_Interp *interp = callPtr->interp;

    if (!Tcl_InterpDeleted(interp)
	    && Tcl_EvalObjEx(interp, callPtr->cmdPtr, TCL_EVAL_GLOBAL)
	    != TCL_OK) {
	Tcl_BackgroundException(interp, TCL_ERROR);
    }
    Tcl_DecrRefCount(callPtr->cmdPtr);
    Tcl_Release(interp);
    ckfree(callPtr);
}

static void
WatchBusProc(
    void *clientData,
    TCL_UNUSED(int))		/* mask */
{
    AppearanceWatch *w = (AppearanceWatch *) clientData;

    while (w->bus != NULL && sd_bus_process(w->bus, NULL) > 0) {
	/* Each call dispatches one message. */
    }
}

/*
 *----------------------------------------------------------------------
 * StopWatch, DeleteWatch --
 *
 *	StopWatch closes the connection of a watch.  DeleteWatch frees the
 *	watch when its interpreter is deleted.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Removes the file handler, the match, and the connection.
 *----------------------------------------------------------------------
 */

static void
StopWatch(
    AppearanceWatch *w)
{
    if (w->fd >= 0) {
	Tcl_DeleteFileHandler(w->fd);
	w->fd = -1;
    }
    if (w->slot != NULL) {
	sd_bus_slot_unref(w->slot);
	w->slot = NULL;
    }
    if (w->bus != NULL) {
	sd_bus_flush_close_unref(w->bus);
	w->bus = NULL;
    }
    if (w->cmdPtr != NULL) {
	Tcl_DecrRefCount(w->cmdPtr);
	w->cmdPtr = NULL;
    }
}

static void
DeleteWatch(
    void *clientData,
    TCL_UNUSED(Tcl_Interp *))
{
    AppearanceWatch *w = (AppearanceWatch *) clientData;

    StopWatch(w);
    ckfree(w);
}

/*
 *----------------------------------------------------------------------
 * StartWatch --
 *
 *	Open the connection of a watch and add the match for the signal
 *	SettingChanged of the settings portal.  The match names no sender:
 *	the portal of each desktop has its own name.
 *
 * Results:
 *	1 if the watch runs, else 0 (no session bus).
 *
 * Side effects:
 *	Opens a connection to the session bus, and adds a file handler.
 *----------------------------------------------------------------------
 */

static int
StartWatch(
    AppearanceWatch *w)
{
    if (sd_bus_open_user(&w->bus) < 0) {
	w->bus = NULL;
	return 0;
    }
    sd_bus_set_method_call_timeout(w->bus, 1000000);
    if (sd_bus_match_signal(w->bus, &w->slot, NULL,
	    "/org/freedesktop/portal/desktop",
	    "org.freedesktop.portal.Settings", "SettingChanged",
	    SettingChanged, w) < 0) {
	sd_bus_flush_close_unref(w->bus);
	w->bus = NULL;
	w->slot = NULL;
	return 0;
    }
    w->fd = sd_bus_get_fd(w->bus);
    if (w->fd < 0) {
	StopWatch(w);
	return 0;
    }
    Tcl_CreateFileHandler(w->fd, TCL_READABLE, WatchBusProc, w);
    return 1;
}

/*
 *----------------------------------------------------------------------
 * AppearanceObjCmd --
 *
 *	The command "::tk::wayland::appearance ?watch ?cmd??".  With no
 *	argument, it gives a dict of the settings that ReadAppearance found:
 *	empty when there is no portal.  "watch cmd" calls the command prefix
 *	cmd with a key and its value at each change of a setting of
 *	org.freedesktop.appearance; "watch {}" stops that; "watch" gives the
 *	command.  A safe interpreter gets an empty dict and no watch.
 *
 * Results:
 *	A standard Tcl result.
 *
 * Side effects:
 *	See ReadAppearance and StartWatch.
 *----------------------------------------------------------------------
 */

static int
AppearanceObjCmd(
    TCL_UNUSED(void *),
    Tcl_Interp *interp,
    Tcl_Size objc,
    Tcl_Obj *const objv[])
{
    Tcl_Obj *dictPtr;
    AppearanceWatch *w;
    Tcl_Size length;

    if (objc == 1) {
	dictPtr = Tcl_NewDictObj();
	if (!Tcl_IsSafe(interp)) {
	    ReadAppearance(dictPtr);
	}
	Tcl_SetObjResult(interp, dictPtr);
	return TCL_OK;
    }
    if (objc > 3 || strcmp(Tcl_GetString(objv[1]), "watch") != 0) {
	Tcl_WrongNumArgs(interp, 1, objv, "?watch ?command??");
	return TCL_ERROR;
    }
    w = (AppearanceWatch *) Tcl_GetAssocData(interp, WATCH_KEY, NULL);
    if (objc == 2) {
	if (w != NULL && w->cmdPtr != NULL) {
	    Tcl_SetObjResult(interp, w->cmdPtr);
	}
	return TCL_OK;
    }
    if (Tcl_IsSafe(interp)) {
	return TCL_OK;
    }
    if (w == NULL) {
	w = (AppearanceWatch *) ckalloc(sizeof(AppearanceWatch));
	memset(w, 0, sizeof(AppearanceWatch));
	w->interp = interp;
	w->fd = -1;
	Tcl_SetAssocData(interp, WATCH_KEY, DeleteWatch, w);
    }
    (void) Tcl_GetStringFromObj(objv[2], &length);
    if (length == 0) {
	StopWatch(w);
	return TCL_OK;
    }
    if (w->bus == NULL && !StartWatch(w)) {
	return TCL_OK;
    }
    if (w->cmdPtr != NULL) {
	Tcl_DecrRefCount(w->cmdPtr);
    }
    w->cmdPtr = objv[2];
    Tcl_IncrRefCount(w->cmdPtr);
    return TCL_OK;
}

/*
 *----------------------------------------------------------------------
 * Ttk_WaylandPlatformInit --
 *
 *	Make the "modern" theme, with "clam" as its parent, and register
 *	its elements and the command ::tk::wayland::appearance.  The styles
 *	and the layouts are in modernTheme.tcl.
 *
 * Results:
 *	A standard Tcl result.
 *
 * Side effects:
 *	Creates the theme and the command.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int
Ttk_WaylandPlatformInit(
    Tcl_Interp *interp)
{
    static const struct {
	const char *name;
	const Ttk_ElementSpec *spec;
	void *clientData;
    } elements[] = {
	{"Modern.border", &RoundBorderSpec, NULL},
	{"Button.border", &RoundBorderSpec, NULL},
	{"Menubutton.border", &RoundBorderSpec, NULL},
	{"Labelframe.border", &RoundBorderSpec, NULL},
	{"Toolbutton.border", &SegmentSpec, NULL},
	{"Notebook.client", &ClientSpec, NULL},
	{"Notebook.tab", &NoFillSpec, NULL},
	{"Modern.field", &RoundFieldSpec, NULL},
	{"Entry.field", &RoundFieldSpec, NULL},
	{"Combobox.field", &RoundFieldSpec, NULL},
	{"Spinbox.field", &RoundFieldSpec, NULL},
	{"Treeview.field", &RoundFieldSpec, NULL},
	{"Checkbutton.indicator", &IndicatorSpec, NULL},
	{"Radiobutton.indicator", &IndicatorSpec, INT2PTR(INDICATOR_CIRCLE)},
	{"Switch.indicator", &IndicatorSpec, INT2PTR(INDICATOR_SWITCH)},
	{"Modern.pill", &PillSpec, NULL},
	{"Scrollbar.thumb", &PillSpec, NULL},
	{"Modern.trough", &TroughSpec, NULL},
	{"Scrollbar.trough", &TroughSpec, NULL},
	{"Scale.slider", &SliderSpec, NULL},
	{"Scale.trough", &TroughSpec, NULL},
	{"Progressbar.pbar", &PillSpec, NULL},
	{"Progressbar.trough", &TroughSpec, NULL},
	{"Modern.underline", &UnderlineSpec, NULL},
	{"Modern.downchevron", &ChevronSpec, NULL},
	{"Modern.upchevron", &ChevronSpec, INT2PTR(1)},
	{"Spinbox.downarrow", &ChevronSpec, NULL},
	{"Spinbox.uparrow", &ChevronSpec, INT2PTR(1)},
    };
    Ttk_Theme parent = Ttk_GetTheme(interp, "clam");
    Ttk_Theme theme = Ttk_CreateTheme(interp, "modern", parent);
    size_t i;

    if (theme == NULL) {
	return TCL_ERROR;
    }
    for (i = 0; i < sizeof(elements) / sizeof(elements[0]); i++) {
	Ttk_RegisterElement(interp, theme, elements[i].name,
		elements[i].spec, elements[i].clientData);
    }
    Tcl_CreateObjCommand2(interp, "::tk::wayland::appearance",
	    AppearanceObjCmd, NULL, NULL);
    Tcl_PkgProvide(interp, "ttk::theme::modern", TTK_VERSION);
    return TCL_OK;
}
