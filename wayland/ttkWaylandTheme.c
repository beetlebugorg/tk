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
 *	Modern.pill	 A fill with round ends, for the thumb of a scroll
 *			 bar, the slider of a scale, and the bar of a progress
 *			 bar.
 *	Modern.trough	 The same, with options -troughcolor and others, for
 *			 the troughs.
 *	Modern.underline A bar at the bottom of the parcel, for the selected
 *			 tab of a notebook.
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
 *	the theme from these elements.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkInt.h"
#include "ttk/ttkTheme.h"
#include "tkWaylandInt.h"

/*
 * Read a color option.  An empty value gives 0: the part is not drawn.
 */

static int
GetColor(
    Tk_Window tkwin,
    Tcl_Obj *obj,
    TkWlColor *colorPtr)
{
    XColor *xc;
    const char *name;

    /*
     * Some options are strings, so that they can be empty: the color is
     * looked up here, not through Tk_GetColorFromObj, which needs a color
     * that the option code allocated.
     */
    if (obj == NULL) {
	return 0;
    }
    name = Tcl_GetString(obj);
    if (name[0] == '\0') {
	return 0;
    }
    xc = Tk_GetColor(NULL, tkwin, name);
    if (xc == NULL) {
	return 0;
    }
    *colorPtr = TkWaylandXColorToColor(xc);
    Tk_FreeColor(xc);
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
	offsetof(RoundBorder, backgroundObj), "#ffffff" },
    { "-bordercolor", TK_OPTION_COLOR,
	offsetof(RoundBorder, borderColorObj), "#c7c7cc" },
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
	offsetof(RoundBorder, backgroundObj), "#ffffff" },
    { "-bordercolor", TK_OPTION_COLOR,
	offsetof(RoundBorder, borderColorObj), "#c7c7cc" },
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

static const Ttk_ElementSpec RoundFieldSpec = {
    TK_STYLE_VERSION_2,
    sizeof(RoundBorder),
    RoundFieldOptions,
    RoundBorderSize,
    RoundBorderDraw
};

/*
 *----------------------------------------------------------------------
 * Checkbutton.indicator, Radiobutton.indicator --
 *----------------------------------------------------------------------
 */

typedef struct {
    Tcl_Obj *sizeObj;
    Tcl_Obj *marginObj;
    Tcl_Obj *backgroundObj;
    Tcl_Obj *borderColorObj;
    Tcl_Obj *selectColorObj;
    Tcl_Obj *markColorObj;
} Indicator;

static const Ttk_ElementOptionSpec IndicatorOptions[] = {
    { "-indicatorsize", TK_OPTION_PIXELS,
	offsetof(Indicator, sizeObj), "16" },
    { "-indicatormargin", TK_OPTION_STRING,
	offsetof(Indicator, marginObj), "0 0 8 0" },
    { "-indicatorbackground", TK_OPTION_COLOR,
	offsetof(Indicator, backgroundObj), "#ffffff" },
    { "-bordercolor", TK_OPTION_COLOR,
	offsetof(Indicator, borderColorObj), "#c7c7cc" },
    { "-indicatorcolor", TK_OPTION_COLOR,
	offsetof(Indicator, selectColorObj), "#2563eb" },
    { "-indicatorforeground", TK_OPTION_COLOR,
	offsetof(Indicator, markColorObj), "#ffffff" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

static void
IndicatorSize(
    TCL_UNUSED(void *),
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

    Ttk_GetPaddingFromObj(NULL, tkwin, e->marginObj, &margin);
    *widthPtr = size + Ttk_PaddingWidth(margin);
    *heightPtr = size + Ttk_PaddingHeight(margin);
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
    int isRadio = (clientData != NULL);
    TkWaylandDrawingContext dc;
    TkWlColor bg, edge, sel, mark;
    Ttk_Padding margin;
    int size = GetInt(tkwin, e->sizeObj, 16);
    int on = (state & (TTK_STATE_SELECTED | TTK_STATE_ALTERNATE)) != 0;
    float x, y, s = (float) size;

    Ttk_GetPaddingFromObj(NULL, tkwin, e->marginObj, &margin);
    b = Ttk_PadBox(b, margin);
    x = (float) b.x;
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
    if (state & TTK_STATE_DISABLED) {
	bg.a *= 0.5f;
	edge.a *= 0.5f;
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
	if (state & TTK_STATE_DISABLED) {
	    mark.a *= 0.5f;
	}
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
} Pill;

static const Ttk_ElementOptionSpec PillOptions[] = {
    { "-background", TK_OPTION_STRING,
	offsetof(Pill, backgroundObj), "#999999" },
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
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

/*
 * A slider (of a scale) is the same element too, with -slidercolor and
 * -sliderbordercolor, so that its fill differs from the background of
 * the scale, and with the size from -sliderlength and -sliderthickness.
 */

static const Ttk_ElementOptionSpec SliderOptions[] = {
    { "-slidercolor", TK_OPTION_STRING,
	offsetof(Pill, backgroundObj), "#ffffff" },
    { "-sliderbordercolor", TK_OPTION_STRING,
	offsetof(Pill, borderColorObj), "#c7c7cc" },
    { "-sliderinset", TK_OPTION_PIXELS,
	offsetof(Pill, insetObj), "0" },
    { "-sliderlength", TK_OPTION_PIXELS,
	offsetof(Pill, widthObj), "16" },
    { "-sliderthickness", TK_OPTION_PIXELS,
	offsetof(Pill, heightObj), "16" },
    { "-sliderpill", TK_OPTION_PIXELS,
	offsetof(Pill, thicknessObj), "0" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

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
    TkWlRRoundedRect(dc.r, b.x + 8.0f, (float) (b.y + b.height - h),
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
	offsetof(Chevron, colorObj), "#6e6e73" },
    { "-arrowsize", TK_OPTION_PIXELS,
	offsetof(Chevron, sizeObj), "16" },
    { NULL, TK_OPTION_BOOLEAN, 0, NULL }
};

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
 * Ttk_WaylandPlatformInit --
 *
 *	Make the "modern" theme, with "clam" as its parent, and register
 *	its elements.  The styles and the layouts are in modernTheme.tcl.
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int
Ttk_WaylandPlatformInit(
    Tcl_Interp *interp)
{
    Ttk_Theme parent = Ttk_GetTheme(interp, "clam");
    Ttk_Theme theme = Ttk_CreateTheme(interp, "modern", parent);

    if (theme == NULL) {
	return TCL_ERROR;
    }
    static const struct {
	const char *name;
	const Ttk_ElementSpec *spec;
	void *clientData;
    } elements[] = {
	{"Modern.border", &RoundBorderSpec, NULL},
	{"Button.border", &RoundBorderSpec, NULL},
	{"Menubutton.border", &RoundBorderSpec, NULL},
	{"Labelframe.border", &RoundBorderSpec, NULL},
	{"Notebook.client", &RoundBorderSpec, NULL},
	{"Modern.field", &RoundFieldSpec, NULL},
	{"Entry.field", &RoundFieldSpec, NULL},
	{"Combobox.field", &RoundFieldSpec, NULL},
	{"Spinbox.field", &RoundFieldSpec, NULL},
	{"Treeview.field", &RoundFieldSpec, NULL},
	{"Checkbutton.indicator", &IndicatorSpec, NULL},
	{"Radiobutton.indicator", &IndicatorSpec, INT2PTR(1)},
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
    size_t i;

    for (i = 0; i < sizeof(elements) / sizeof(elements[0]); i++) {
	Ttk_RegisterElement(interp, theme, elements[i].name,
		elements[i].spec, elements[i].clientData);
    }
    Tcl_PkgProvide(interp, "ttk::theme::modern", TTK_VERSION);
    return TCL_OK;
}
