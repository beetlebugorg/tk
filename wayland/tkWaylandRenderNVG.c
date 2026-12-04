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
 *	The device makes the NanoVG context: with OpenGL ES on the GL
 *	device.  TkWlCreateRenderer gives a renderer with a new context.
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
static void NResetTransform(TkWlRenderer *r) { nvgResetTransform(VG(r)); }
static void NRotate(TkWlRenderer *r, float a) { nvgRotate(VG(r), a); }
static void NBeginFrame(TkWlRenderer *r, float w, float h, float ratio) {
    nvgBeginFrame(VG(r), w, h, ratio);
}
static void NEndFrame(TkWlRenderer *r) { nvgEndFrame(VG(r)); }
static void NCancelFrame(TkWlRenderer *r) { nvgCancelFrame(VG(r)); }
static void NBeginPath(TkWlRenderer *r) { nvgBeginPath(VG(r)); }
static void NMoveTo(TkWlRenderer *r, float x, float y) {
    nvgMoveTo(VG(r), x, y);
}
static void NLineTo(TkWlRenderer *r, float x, float y) {
    nvgLineTo(VG(r), x, y);
}
static void NQuadTo(TkWlRenderer *r, float cx, float cy, float x,
	float y) {
    nvgQuadTo(VG(r), cx, cy, x, y);
}
static void NBezierTo(TkWlRenderer *r, float c1x, float c1y, float c2x,
	float c2y, float x, float y) {
    nvgBezierTo(VG(r), c1x, c1y, c2x, c2y, x, y);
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
static int NCreateImage(TkWlRenderer *r, int width, int height, int flags,
	const unsigned char *rgba) {
    return nvgCreateImageRGBA(VG(r), width, height, flags, rgba);
}
static void NImageSize(TkWlRenderer *r, int image, int *w, int *h) {
    nvgImageSize(VG(r), image, w, h);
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
static void NFillImage(TkWlRenderer *r, float x, float y, float w, float h,
	int image, float alpha) {
    nvgFillPaint(VG(r), nvgImagePattern(VG(r), x, y, w, h, 0.0f, image,
	    alpha));
}
static void NCompositeOperation(TkWlRenderer *r, int op) {
    nvgGlobalCompositeOperation(VG(r), op);
}
static void NShapeAntiAlias(TkWlRenderer *r, int enabled) {
    nvgShapeAntiAlias(VG(r), enabled);
}
static void NFill(TkWlRenderer *r) { nvgFill(VG(r)); }
static void NStroke(TkWlRenderer *r) { nvgStroke(VG(r)); }
static int NFindFont(TkWlRenderer *r, const char *name) {
    return nvgFindFont(VG(r), name);
}
static int NCreateFont(TkWlRenderer *r, const char *name,
	const char *path) {
    return nvgCreateFont(VG(r), name, path);
}
static int NCreateFontMem(TkWlRenderer *r, const char *name,
	unsigned char *data, int size, int freeData, int index) {
    return nvgCreateFontMemAtIndex(VG(r), name, data, size, freeData, index);
}
static int NAddFallbackFont(TkWlRenderer *r, int base, int fallback) {
    return nvgAddFallbackFontId(VG(r), base, fallback);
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
static int NTextGlyphPositions(TkWlRenderer *r, float x, float y,
	const char *s, const char *e, TkWlGlyphPosition *positions,
	int max) {
    return nvgTextGlyphPositions(VG(r), x, y, s, e,
	    (NVGglyphPosition *) positions, max);
}

static const TkWlRendererProcs nvgProcs = {
    .name = "nanovg",
    .save = NSave,
    .restore = NRestore,
    .translate = NTranslate,
    .scale = NScale,
    .scissor = NScissor,
    .resetTransform = NResetTransform,
    .rotate = NRotate,
    .beginFrame = NBeginFrame,
    .endFrame = NEndFrame,
    .cancelFrame = NCancelFrame,
    .beginPath = NBeginPath,
    .moveTo = NMoveTo,
    .lineTo = NLineTo,
    .quadTo = NQuadTo,
    .bezierTo = NBezierTo,
    .arc = NArc,
    .rect = NRect,
    .roundedRect = NRoundedRect,
    .circle = NCircle,
    .closePath = NClosePath,
    .pathWinding = NPathWinding,
    .fillColor = NFillColor,
    .strokeColor = NStrokeColor,
    .strokeWidth = NStrokeWidth,
    .lineCap = NLineCap,
    .lineJoin = NLineJoin,
    .fillPattern = NFillPattern,
    .strokePattern = NStrokePattern,
    .fillGradient = NFillGradient,
    .fillImage = NFillImage,
    .compositeOperation = NCompositeOperation,
    .shapeAntiAlias = NShapeAntiAlias,
    .fill = NFill,
    .stroke = NStroke,
    .createImage = NCreateImage,
    .deleteImage = NDeleteImage,
    .imageSize = NImageSize,
    .findFont = NFindFont,
    .createFont = NCreateFont,
    .createFontMem = NCreateFontMem,
    .addFallbackFont = NAddFallbackFont,
    .fontFace = NFontFace,
    .fontSize = NFontSize,
    .textAlign = NTextAlign,
    .text = NText,
    .textBounds = NTextBounds,
    .textGlyphPositions = NTextGlyphPositions
};

/*
 *----------------------------------------------------------------------
 *
 * TkWlCreateRenderer --
 *
 *	Makes a renderer: a NanoVG context of the device of the process.
 *	With the GL device, the context of owner must be current, and the
 *	renderer draws with that context.
 *
 * Results:
 *	The renderer, or NULL if the device cannot make a context.
 *
 * Side effects:
 *	Allocates the renderer and its NanoVG context.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWlRenderer *
TkWlCreateRenderer(
    TkWlWindow *owner,
    int flags)			/* TKWL_ANTIALIAS and others. */
{
    TkWlRenderer *r;

    if (tkWlDevice == NULL) {
	return NULL;
    }
    r = (TkWlRenderer *) ckalloc(sizeof(TkWlRenderer));
    r->procs = &nvgProcs;
    r->data = NULL;
    r->deviceData = NULL;
    r->device = tkWlDevice;
    r->owner = owner;
    if (!tkWlDevice->initRenderer(r, flags) || r->data == NULL) {
	ckfree(r);
	return NULL;
    }
    return r;
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlDeleteRenderer --
 *
 *	Frees a renderer and its NanoVG context.  With the GL device, the
 *	context of the owner must be current.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void
TkWlDeleteRenderer(
    TkWlRenderer *r)
{
    if (r == NULL) {
	return;
    }
    r->device->freeRenderer(r);
    ckfree(r);
}

/*
 *----------------------------------------------------------------------
 *
 * TkWlDeviceInit, TkWlDeviceTerminate --
 *
 *	Choose and open the device of the process before the first window,
 *	and close it after the last window.  The environment variable
 *	TK_WAYLAND_RENDERER chooses the device: "gl" or "cpu".  With no
 *	variable, Tk uses the GL device, and the CPU device if EGL does not
 *	start.
 *
 * Results:
 *	TkWlDeviceInit gives 1 if a device is open, else 0.
 *
 *----------------------------------------------------------------------
 */

const TkWlDevice *tkWlDevice = NULL;

/*
 * TkWlDevicePrepare starts the slow part of the start of the device that
 * TkWlDeviceInit will choose, when the device can do it in the
 * background.  TkWlInit calls it once it has the globals.
 */

MODULE_SCOPE void
TkWlDevicePrepare(void)
{
    const char *name = getenv("TK_WAYLAND_RENDERER");

    if (tkWlDevice == NULL && (name == NULL || strcmp(name, "cpu") != 0)
	    && tkWlGLDevice.prepare != NULL) {
	tkWlGLDevice.prepare();
    }
}

MODULE_SCOPE int
TkWlDeviceInit(void)
{
    const char *name = getenv("TK_WAYLAND_RENDERER");

    if (tkWlDevice != NULL) {
	return 1;
    }
    if (name == NULL || strcmp(name, "cpu") != 0) {
	if (tkWlGLDevice.init()) {
	    tkWlDevice = &tkWlGLDevice;
	    return 1;
	}
	if (name != NULL && strcmp(name, "gl") == 0) {
	    return 0;
	}
    }
    if (tkWlCPUDevice.init()) {
	tkWlDevice = &tkWlCPUDevice;
	return 1;
    }
    return 0;
}

MODULE_SCOPE void
TkWlDeviceTerminate(void)
{
    if (tkWlDevice != NULL) {
	tkWlDevice->terminate();
	tkWlDevice = NULL;
    }
}
