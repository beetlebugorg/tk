/*
 * tkWaylandRenderNVG.c --
 *
 *	The NanoVG renderer of the Wayland port (see tkWaylandRender.h).
 *	Each procedure makes the NanoVG call of the same name on the NanoVG
 *	context of the renderer, so the pixels are the same as when the
 *	port called NanoVG directly.  A pattern is an image pattern of
 *	NanoVG with the color of the pattern as its inner and outer color,
 *	which tints the white texels of a stipple.
 *
 *	TkWlNVGRenderer gives the renderer of a NanoVG context.  It keeps
 *	one renderer for each context, so a caller can ask for it on each
 *	draw.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkInt.h"
#include "tkWaylandInt.h"
#include "tkWaylandRender.h"
#include "nanovg.h"

#define VG(r) ((NVGcontext *) (r)->data)

static NVGcolor
ToNVG(
    TkWlColor c)
{
    NVGcolor n;

    n.r = c.r;
    n.g = c.g;
    n.b = c.b;
    n.a = c.a;
    return n;
}

static NVGpaint
PatternPaint(
    TkWlRenderer *r,
    const TkWlPattern *p)
{
    NVGpaint paint = nvgImagePattern(VG(r), p->x, p->y, p->width,
	    p->height, 0.0f, p->image, 1.0f);

    paint.innerColor = ToNVG(p->color);
    paint.outerColor = ToNVG(p->color);
    return paint;
}

static void NSave(TkWlRenderer *r) { nvgSave(VG(r)); }
static void NRestore(TkWlRenderer *r) { nvgRestore(VG(r)); }
static void NTranslate(TkWlRenderer *r, float x, float y) {
    nvgTranslate(VG(r), x, y);
}
static void NScale(TkWlRenderer *r, float x, float y) {
    nvgScale(VG(r), x, y);
}
static void NScissor(TkWlRenderer *r, float x, float y, float w, float h) {
    nvgScissor(VG(r), x, y, w, h);
}
static void NBeginPath(TkWlRenderer *r) { nvgBeginPath(VG(r)); }
static void NMoveTo(TkWlRenderer *r, float x, float y) {
    nvgMoveTo(VG(r), x, y);
}
static void NLineTo(TkWlRenderer *r, float x, float y) {
    nvgLineTo(VG(r), x, y);
}
static void NArc(TkWlRenderer *r, float cx, float cy, float radius,
	float a0, float a1, int dir) {
    nvgArc(VG(r), cx, cy, radius, a0, a1, dir);
}
static void NRect(TkWlRenderer *r, float x, float y, float w, float h) {
    nvgRect(VG(r), x, y, w, h);
}
static void NRoundedRect(TkWlRenderer *r, float x, float y, float w,
	float h, float radius) {
    nvgRoundedRect(VG(r), x, y, w, h, radius);
}
static void NFillGradient(TkWlRenderer *r, float sx, float sy, float ex,
	float ey, TkWlColor inner, TkWlColor outer) {
    nvgFillPaint(VG(r), nvgLinearGradient(VG(r), sx, sy, ex, ey,
	    ToNVG(inner), ToNVG(outer)));
}
static int NCreateImage(TkWlRenderer *r, int width, int height,
	const unsigned char *rgba) {
    return nvgCreateImageRGBA(VG(r), width, height, 0, rgba);
}
static void NDeleteImage(TkWlRenderer *r, int image) {
    nvgDeleteImage(VG(r), image);
}
static void NCircle(TkWlRenderer *r, float cx, float cy, float radius) {
    nvgCircle(VG(r), cx, cy, radius);
}
static void NClosePath(TkWlRenderer *r) { nvgClosePath(VG(r)); }
static void NPathWinding(TkWlRenderer *r, int dir) {
    nvgPathWinding(VG(r), dir);
}
static void NFillColor(TkWlRenderer *r, TkWlColor c) {
    nvgFillColor(VG(r), ToNVG(c));
}
static void NStrokeColor(TkWlRenderer *r, TkWlColor c) {
    nvgStrokeColor(VG(r), ToNVG(c));
}
static void NStrokeWidth(TkWlRenderer *r, float width) {
    nvgStrokeWidth(VG(r), width);
}
static void NLineCap(TkWlRenderer *r, int cap) {
    nvgLineCap(VG(r), cap);
}
static void NLineJoin(TkWlRenderer *r, int join) {
    nvgLineJoin(VG(r), join);
}
static void NFillPattern(TkWlRenderer *r, const TkWlPattern *p) {
    nvgFillPaint(VG(r), PatternPaint(r, p));
}
static void NStrokePattern(TkWlRenderer *r, const TkWlPattern *p) {
    nvgStrokePaint(VG(r), PatternPaint(r, p));
}
static void NFill(TkWlRenderer *r) { nvgFill(VG(r)); }
static void NStroke(TkWlRenderer *r) { nvgStroke(VG(r)); }
static int NFindFont(TkWlRenderer *r, const char *name) {
    return nvgFindFont(VG(r), name);
}
static void NFontFace(TkWlRenderer *r, int font) {
    nvgFontFaceId(VG(r), font);
}
static void NFontSize(TkWlRenderer *r, float size) {
    nvgFontSize(VG(r), size);
}
static void NTextAlign(TkWlRenderer *r, int align) {
    nvgTextAlign(VG(r), align);
}
static float NText(TkWlRenderer *r, float x, float y, const char *s,
	const char *e) {
    return nvgText(VG(r), x, y, s, e);
}
static float NTextBounds(TkWlRenderer *r, float x, float y, const char *s,
	const char *e, float *bounds) {
    return nvgTextBounds(VG(r), x, y, s, e, bounds);
}

static const TkWlRendererProcs nvgProcs = {
    "nanovg",
    NSave, NRestore, NTranslate, NScale, NScissor,
    NBeginPath, NMoveTo, NLineTo, NArc, NRect, NRoundedRect, NCircle,
    NClosePath,
    NPathWinding,
    NFillColor, NStrokeColor, NStrokeWidth, NLineCap, NLineJoin,
    NFillPattern, NStrokePattern, NFillGradient,
    NFill, NStroke,
    NCreateImage, NDeleteImage,
    NFindFont, NFontFace, NFontSize, NTextAlign, NText, NTextBounds
};

/*
 *----------------------------------------------------------------------
 *
 * TkWlNVGRenderer --
 *
 *	The renderer that draws with a NanoVG context.
 *
 * Results:
 *	The renderer, or NULL for a NULL context.
 *
 * Side effects:
 *	The first call for a context allocates its renderer.  The renderer
 *	stays for the life of the process: there are only a few contexts.
 *
 *----------------------------------------------------------------------
 */

typedef struct RendererItem {
    TkWlRenderer renderer;
    struct RendererItem *nextPtr;
} RendererItem;

static RendererItem *rendererList = NULL;

MODULE_SCOPE TkWlRenderer *
TkWlNVGRenderer(
    NVGcontext *vg)
{
    RendererItem *item;

    if (vg == NULL) {
	return NULL;
    }
    for (item = rendererList; item; item = item->nextPtr) {
	if (item->renderer.data == vg) {
	    return &item->renderer;
	}
    }
    item = (RendererItem *) ckalloc(sizeof(RendererItem));
    item->renderer.procs = &nvgProcs;
    item->renderer.data = vg;
    item->nextPtr = rendererList;
    rendererList = item;
    return &item->renderer;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlNVGContext --
 *
 *	The NanoVG context of a NanoVG renderer, for the code that still
 *	needs NanoVG itself: the creation of images and fonts.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE NVGcontext *
TkWlNVGContext(
    TkWlRenderer *r)
{
    return (r && r->procs == &nvgProcs) ? VG(r) : NULL;
}
