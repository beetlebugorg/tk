/*
 * tkWayland3D.c --
 *
 *	This file contains the platform specific routines for drawing 3d
 *	borders in the Motif style for Wayland/NanoVG.
 *
 * Copyright © 1996 Sun Microsystems Inc.
 * Copyright © 2026 Kevin Walzer
 *
 * See the file "license.terms" for information on usage and redistribution of
 * this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkInt.h"
#include "tk3d.h"
#include "tkWaylandInt.h"

/*
 * SnapRect --
 *
 *	A rectangle of a bevel, with its edges on whole framebuffer pixels
 *	(TkWaylandSnapRect).
 */

static void
SnapRect(
    TkWaylandDrawingContext *dcPtr,
    float x, float y, float w, float h)
{
    TkWaylandSnapRect(dcPtr, &x, &y, &w, &h);
    TkWlRRect(dcPtr->r, x, y, w, h);
}

/*
 * This structure is used to keep track of the extra colors used by Wayland 3D
 * borders. Now includes color storage.
 */

typedef struct {
    TkBorder info;
    TkWlColor solidColor;	/* Used to draw solid relief. */
    TkWlColor lightColor;        /* Cached light shadow color */
    TkWlColor darkColor;         /* Cached dark shadow color */
    TkWlColor bgColor;           /* Cached background color */
} WaylandBorder;

/*
 *----------------------------------------------------------------------
 *
 * TkpGetBorder --
 *
 *	This function allocates a new TkBorder structure.
 *
 * Results:
 *	Returns a newly allocated TkBorder.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

TkBorder *
TkpGetBorder(void)
{
    WaylandBorder *borderPtr = (WaylandBorder *)Tcl_Alloc(sizeof(WaylandBorder));

    /* Initialize colors to black/white defaults. */
    borderPtr->solidColor = TkWlRGB(0, 0, 0);
    borderPtr->lightColor = TkWlRGB(255, 255, 255);
    borderPtr->darkColor  = TkWlRGB(128, 128, 128);
    borderPtr->bgColor    = TkWlRGB(192, 192, 192);

    return (TkBorder *) borderPtr;
}

/*
 *----------------------------------------------------------------------
 *
 * TkpFreeBorder --
 *
 *	This function frees any colors allocated by the platform specific part
 *	of this module.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	May deallocate some colors.
 *
 *----------------------------------------------------------------------
 */

void
TkpFreeBorder(
    TCL_UNUSED(TkBorder *))
{
    /*
     * NanoVG colors are just structs, no explicit freeing needed.
     * This function kept for compatibility.
     */
}

/*
 *----------------------------------------------------------------------
 *
 * Tk_3DVerticalBevel --
 *
 *	This procedure draws a vertical bevel along one side of an object.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Graphics are drawn in drawable.
 *
 *----------------------------------------------------------------------
 */

void
Tk_3DVerticalBevel(
    Tk_Window      tkwin,
    Drawable       drawable,
    Tk_3DBorder    border,
    int x, int y, int width, int height,
    int            leftBevel,
    int            relief)
{
    TkBorder               *borderPtr      = (TkBorder *) border;
    WaylandBorder          *waylandBorderPtr = (WaylandBorder *) borderPtr;
    TkWaylandDrawingContext dc;
    TkWlColor                leftColor, rightColor;

    /* Guard against invalid dimensions. */
    if (width <= 0 || height <= 0) return;

    if ((borderPtr->lightGC == NULL) && (relief != TK_RELIEF_FLAT)) {
        TkpGetShadows(borderPtr, tkwin);
    }

    /* Sync cached colors from XColor pointers. */
    if (borderPtr->bgColorPtr) {
        waylandBorderPtr->bgColor = TkWaylandXColorToColor(borderPtr->bgColorPtr);
    }
    if (borderPtr->lightColorPtr) {
        waylandBorderPtr->lightColor = TkWaylandXColorToColor(borderPtr->lightColorPtr);
    }
    if (borderPtr->darkColorPtr) {
        waylandBorderPtr->darkColor = TkWaylandXColorToColor(borderPtr->darkColorPtr);
    }

    int rc = TkWaylandBeginDraw(drawable, borderPtr->bgGC, &dc);
    if (rc != TCL_OK) {
	printf("BeginDraw failed in Tk_3DVerticalBevel\n");
	return;
    }

    switch (relief) {
    case TK_RELIEF_RAISED:
        TkWlRBeginPath(dc.r);
        SnapRect(&dc, (float)x, (float)y, (float)width, (float)height);
        TkWlRFillColor(dc.r, leftBevel ? waylandBorderPtr->lightColor :
                     waylandBorderPtr->darkColor);
        TkWlRFill(dc.r);
        break;

    case TK_RELIEF_SUNKEN:
        TkWlRBeginPath(dc.r);
        SnapRect(&dc, (float)x, (float)y, (float)width, (float)height);
        TkWlRFillColor(dc.r, leftBevel ? waylandBorderPtr->darkColor :
                     waylandBorderPtr->lightColor);
        TkWlRFill(dc.r);
        break;

    case TK_RELIEF_RIDGE:
        leftColor  = waylandBorderPtr->lightColor;
        rightColor = waylandBorderPtr->darkColor;
        goto ridgeGroove;

    case TK_RELIEF_GROOVE:
        leftColor  = waylandBorderPtr->darkColor;
        rightColor = waylandBorderPtr->lightColor;
    ridgeGroove: {
            int half = width / 2;
            if (!leftBevel && (width & 1)) {
                half++;
            }
            TkWlRBeginPath(dc.r);
            SnapRect(&dc, (float)x, (float)y, (float)half, (float)height);
            TkWlRFillColor(dc.r, leftColor);
            TkWlRFill(dc.r);

            TkWlRBeginPath(dc.r);
            SnapRect(&dc, (float)(x + half), (float)y,
                    (float)(width - half), (float)height);
            TkWlRFillColor(dc.r, rightColor);
            TkWlRFill(dc.r);
            break;
        }

    case TK_RELIEF_FLAT:
        TkWlRBeginPath(dc.r);
        SnapRect(&dc, (float)x, (float)y, (float)width, (float)height);
        TkWlRFillColor(dc.r, waylandBorderPtr->bgColor);
        TkWlRFill(dc.r);
        break;

    case TK_RELIEF_SOLID:
        TkWlRBeginPath(dc.r);
        SnapRect(&dc, (float)x, (float)y, (float)width, (float)height);
        TkWlRFillColor(dc.r, waylandBorderPtr->solidColor);
        TkWlRFill(dc.r);
        break;
    }

    TkWaylandEndDraw(&dc);
}

/*
 *----------------------------------------------------------------------
 *
 * Tk_3DHorizontalBevel --
 *
 *	This procedure draws a horizontal bevel along one side of an object.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Graphics are drawn in drawable.
 *
 *----------------------------------------------------------------------
 */

void
Tk_3DHorizontalBevel(
    Tk_Window      tkwin,
    Drawable       drawable,
    Tk_3DBorder    border,
    int x, int y, int width, int height,
    int            leftIn,
    int            rightIn,
    int            topBevel,
    int            relief)
{
    TkBorder               *borderPtr       = (TkBorder *) border;
    WaylandBorder          *waylandBorderPtr = (WaylandBorder *) borderPtr;
    TkWaylandDrawingContext dc;
    TkWlColor                topColor, bottomColor;
    int                     bottom, halfway, x1, x2, x1Delta, x2Delta;

    /* Guard against invalid dimensions. */
    if (width <= 0 || height <= 0) return;

    if ((borderPtr->lightGC == NULL) && (relief != TK_RELIEF_FLAT) &&
        (relief != TK_RELIEF_SOLID)) {
        TkpGetShadows(borderPtr, tkwin);
    }

    /* Sync cached colors from XColor pointers. */
    if (borderPtr->bgColorPtr) {
        waylandBorderPtr->bgColor = TkWaylandXColorToColor(borderPtr->bgColorPtr);
    }
    if (borderPtr->lightColorPtr) {
        waylandBorderPtr->lightColor = TkWaylandXColorToColor(borderPtr->lightColorPtr);
    }
    if (borderPtr->darkColorPtr) {
        waylandBorderPtr->darkColor = TkWaylandXColorToColor(borderPtr->darkColorPtr);
    }

    int rc = TkWaylandBeginDraw(drawable, borderPtr->bgGC, &dc);
    if (rc != TCL_OK) {
	printf("BeginDraw failed in Tk_3DHorizontalBevel\n");
	return;
    }

    /* Compute top/bottom half colors based on relief. */
    switch (relief) {
    case TK_RELIEF_FLAT:
        topColor = bottomColor = waylandBorderPtr->bgColor;
        break;
    case TK_RELIEF_GROOVE:
        topColor    = waylandBorderPtr->darkColor;
        bottomColor = waylandBorderPtr->lightColor;
        break;
    case TK_RELIEF_RAISED:
        topColor = bottomColor = topBevel ? waylandBorderPtr->lightColor :
            waylandBorderPtr->darkColor;
        break;
    case TK_RELIEF_RIDGE:
        topColor    = waylandBorderPtr->lightColor;
        bottomColor = waylandBorderPtr->darkColor;
        break;
    case TK_RELIEF_SOLID:
        TkWlRBeginPath(dc.r);
        SnapRect(&dc, (float)x, (float)y, (float)width, (float)height);
        TkWlRFillColor(dc.r, waylandBorderPtr->solidColor);
        TkWlRFill(dc.r);
        TkWaylandEndDraw(&dc);
        return;
    case TK_RELIEF_SUNKEN:
        topColor = bottomColor = topBevel ? waylandBorderPtr->darkColor :
            waylandBorderPtr->lightColor;
        break;
    default:
        topColor = bottomColor = waylandBorderPtr->bgColor;
        break;
    }

    /* Compute geometry. */
    x1 = x;
    if (!leftIn) {
        x1 += height;
    }
    x2 = x + width;
    if (!rightIn) {
        x2 -= height;
    }
    x1Delta = leftIn  ?  1 : -1;
    x2Delta = rightIn ? -1 :  1;
    halfway = y + height / 2;
    if (!topBevel && (height & 1)) {
        halfway++;
    }
    bottom = y + height;

    /* Draw one scanline per y coordinate. */
    for ( ; y < bottom; y++) {
        TkWlColor currentColor = (y < halfway) ? topColor : bottomColor;

        TkWlRBeginPath(dc.r);
        SnapRect(&dc, (float)x1, (float)y, (float)(x2 - x1), 1.0f);
        TkWlRFillColor(dc.r, currentColor);
        TkWlRFill(dc.r);

        x1 += x1Delta;
        x2 += x2Delta;
    }

    TkWaylandEndDraw(&dc);
}

/*
 *----------------------------------------------------------------------
 *
 * TkpGetShadows --
 *
 *	This procedure computes the shadow colors for a 3-D border.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	The lightColor and darkColor fields in WaylandBorder get filled in.
 *
 *----------------------------------------------------------------------
 */

void
TkpGetShadows(
    TkBorder  *borderPtr,
    Tk_Window  tkwin)
{
    WaylandBorder *waylandBorderPtr = (WaylandBorder *) borderPtr;
    XColor  lightColor, darkColor;
    int     stressed;
    int     r, g, b;
    float   darkFactor, lightFactor;

    if (borderPtr->lightGC != NULL) {
        return;
    }

    stressed = TkpCmapStressed(tkwin, borderPtr->colormap);

    r = (int) borderPtr->bgColorPtr->red;
    g = (int) borderPtr->bgColorPtr->green;
    b = (int) borderPtr->bgColorPtr->blue;

    if (!stressed && (Tk_Depth(tkwin) >= 6)) {
        darkFactor  = 0.6f;
        lightFactor = 1.4f;
    } else {
        darkFactor  = 0.7f;
        lightFactor = 1.3f;
    }

    /* Dark color. */
    darkColor.red   = (unsigned short)(r * darkFactor);
    darkColor.green = (unsigned short)(g * darkFactor);
    darkColor.blue  = (unsigned short)(b * darkFactor);

    /* Light color. */
    if (!stressed && (Tk_Depth(tkwin) >= 6)) {
        int tmp1, tmp2;

        tmp1 = (int)(r * lightFactor);
        if (tmp1 > MAX_INTENSITY) tmp1 = MAX_INTENSITY;
        tmp2 = (MAX_INTENSITY + r) / 2;
        lightColor.red = (unsigned short)((tmp1 > tmp2) ? tmp1 : tmp2);

        tmp1 = (int)(g * lightFactor);
        if (tmp1 > MAX_INTENSITY) tmp1 = MAX_INTENSITY;
        tmp2 = (MAX_INTENSITY + g) / 2;
        lightColor.green = (unsigned short)((tmp1 > tmp2) ? tmp1 : tmp2);

        tmp1 = (int)(b * lightFactor);
        if (tmp1 > MAX_INTENSITY) tmp1 = MAX_INTENSITY;
        tmp2 = (MAX_INTENSITY + b) / 2;
        lightColor.blue = (unsigned short)((tmp1 > tmp2) ? tmp1 : tmp2);
    } else {
        int tmp;

        tmp = (int)(r * lightFactor);
        lightColor.red   = (unsigned short)(tmp > MAX_INTENSITY ? MAX_INTENSITY : tmp);

        tmp = (int)(g * lightFactor);
        lightColor.green = (unsigned short)(tmp > MAX_INTENSITY ? MAX_INTENSITY : tmp);

        tmp = (int)(b * lightFactor);
        lightColor.blue  = (unsigned short)(tmp > MAX_INTENSITY ? MAX_INTENSITY : tmp);
    }

    borderPtr->darkColorPtr  = Tk_GetColorByValue(tkwin, &darkColor);
    borderPtr->lightColorPtr = Tk_GetColorByValue(tkwin, &lightColor);

    /*
     * Create the light and dark GCs, as tkUnix3d.c does.  Code that draws
     * with Tk_3DBorderGC() (the ttk default theme's size grip, separators
     * and scrollbar arrows, Tk_Draw3DPolygon, etc.) needs these.  Without
     * them the GCs are NULL, TkWaylandApplyGC() returns early, and NanoVG
     * falls back to its default black stroke.  Setting lightGC also makes
     * the early return at the top of this function work, so shadow colors
     * are computed only once per border.
     */
    {
        XGCValues gcValues;

        gcValues.foreground = borderPtr->lightColorPtr->pixel;
        borderPtr->lightGC = Tk_GetGC(tkwin, GCForeground, &gcValues);
        gcValues.foreground = borderPtr->darkColorPtr->pixel;
        borderPtr->darkGC  = Tk_GetGC(tkwin, GCForeground, &gcValues);
    }

    /* Cache colors. */
    if (borderPtr->bgColorPtr) {
        waylandBorderPtr->bgColor = TkWaylandXColorToColor(borderPtr->bgColorPtr);
    }
    if (borderPtr->lightColorPtr) {
        waylandBorderPtr->lightColor = TkWaylandXColorToColor(borderPtr->lightColorPtr);
    }
    if (borderPtr->darkColorPtr) {
        waylandBorderPtr->darkColor = TkWaylandXColorToColor(borderPtr->darkColorPtr);
    }

    if (stressed && borderPtr->shadow == None) {
        borderPtr->shadow = Tk_GetBitmap(NULL, tkwin, "gray50");
        if (borderPtr->shadow == None) {
            Tcl_Panic("TkpGetShadows couldn't allocate bitmap for border");
        }
    }
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
