/*
 * tkWaylandRender.h --
 *
 *	The renderer interface of the Wayland port.  The Xlib emulation and
 *	the widgets of the port say what to draw through this interface: a
 *	path and its fill or stroke, a pattern, and a run of text.  A
 *	renderer says how: tkWaylandRenderNVG.c draws with NanoVG on OpenGL
 *	ES.  Another renderer, for example one on the processor, gives the
 *	same procedures.
 *
 *	The model of the interface is a canvas with a state stack: save and
 *	restore keep the transform, the scissor, the paint, and the font.  A
 *	path is built with beginPath, moveTo, lineTo, arc, rect, circle, and
 *	closePath, then filled or stroked with the current paint.
 *	Coordinates are in pixels of the drawable, y down.
 *
 *	A renderer draws into a target: the backing store of a toplevel, a
 *	pixmap, or the buffer of a popup.  A device (TkWlDevice) makes the
 *	targets and the renderers, and puts a target on the screen.  The
 *	GL device (tkWaylandRenderGL.c) has framebuffer objects and EGL
 *	surfaces.  The CPU device (tkWaylandRenderCPU.c) draws into memory
 *	and puts the pixels on the screen with wl_shm buffers.  Only the
 *	renderer files call NanoVG, OpenGL, or EGL: the test
 *	waylandRenderer.test checks this.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#ifndef _TKWAYLANDRENDER
#define _TKWAYLANDRENDER

/*
 * A color with components from 0 to 1, not premultiplied.
 */

typedef struct TkWlColor {
    float r, g, b, a;
} TkWlColor;

/*
 * An image repeated over the plane, as for a stipple: its top left corner
 * at (x, y), the size of one tile, an image of the renderer, and the
 * color that tints the image.
 */

typedef struct TkWlPattern {
    float x, y, width, height;
    int image;
    TkWlColor color;
} TkWlPattern;

/*
 * The winding of a closed subpath, for pathWinding.
 */

#define TKWL_CCW	1	/* Counter-clockwise: a solid shape. */
#define TKWL_CW		2	/* Clockwise: a hole. */

/*
 * The text alignment bits, for textAlign.
 */

#define TKWL_ALIGN_LEFT		(1 << 0)
#define TKWL_ALIGN_CENTER	(1 << 1)
#define TKWL_ALIGN_RIGHT	(1 << 2)
#define TKWL_ALIGN_TOP		(1 << 3)
#define TKWL_ALIGN_MIDDLE	(1 << 4)
#define TKWL_ALIGN_BOTTOM	(1 << 5)
#define TKWL_ALIGN_BASELINE	(1 << 6)

/*
 * Pi as a float, as NanoVG has it.
 */

#define TKWL_PI		3.14159265358979323846264338327f

/*
 * The caps and the joins of a stroke, for lineCap and lineJoin.
 */

#define TKWL_BUTT	0
#define TKWL_ROUND	1
#define TKWL_SQUARE	2
#define TKWL_BEVEL	3
#define TKWL_MITER	4

/*
 * The flags of createImage: the values of NanoVG.
 */

#define TKWL_IMAGE_GENERATE_MIPMAPS	(1 << 0)
#define TKWL_IMAGE_REPEATX		(1 << 1)
#define TKWL_IMAGE_REPEATY		(1 << 2)
#define TKWL_IMAGE_FLIPY		(1 << 3)
#define TKWL_IMAGE_PREMULTIPLIED	(1 << 4)
#define TKWL_IMAGE_NEAREST		(1 << 5)

/*
 * The composite operations of compositeOperation: the values of NanoVG.
 */

#define TKWL_SOURCE_OVER	0
#define TKWL_COPY		9

/*
 * The flags of TkWlCreateRenderer: the values of NanoVG.
 */

#define TKWL_ANTIALIAS		(1 << 0)
#define TKWL_STENCIL_STROKES	(1 << 1)
#define TKWL_DEBUG		(1 << 2)

/*
 * The position of one glyph, for textGlyphPositions: the layout of
 * NVGglyphPosition.
 */

typedef struct TkWlGlyphPosition {
    const char *str;		/* The start of the glyph in the string. */
    float x;			/* The position of the glyph. */
    float minx, maxx;		/* The bounds of the glyph shape. */
} TkWlGlyphPosition;

/*
 * A rectangle in pixels of a target, y down.
 */

typedef struct TkWlRect {
    float x, y, w, h;
} TkWlRect;

typedef struct TkWlRenderer TkWlRenderer;
typedef struct TkWlDevice TkWlDevice;
typedef struct TkWlWindow TkWlWindow;

/*
 * A target: pixels that a renderer draws into.  The device keeps its own
 * data in the target.
 */

typedef struct TkWlTarget {
    TkWlRenderer *r;		/* The renderer that made the target. */
    int width, height;		/* The size in pixels. */
    void *data;			/* The data of the device. */
} TkWlTarget;

typedef struct TkWlRendererProcs {
    const char *name;

    /* State. */
    void (*save)(TkWlRenderer *r);
    void (*restore)(TkWlRenderer *r);
    void (*translate)(TkWlRenderer *r, float x, float y);
    void (*scale)(TkWlRenderer *r, float x, float y);
    void (*scissor)(TkWlRenderer *r, float x, float y, float w, float h);
    void (*resetTransform)(TkWlRenderer *r);
    void (*rotate)(TkWlRenderer *r, float angle);

    /* Frames: the draw calls between begin and end go to the bound
     * target at the end. */
    void (*beginFrame)(TkWlRenderer *r, float width, float height,
		float pixelRatio);
    void (*endFrame)(TkWlRenderer *r);
    void (*cancelFrame)(TkWlRenderer *r);

    /* Paths. */
    void (*beginPath)(TkWlRenderer *r);
    void (*moveTo)(TkWlRenderer *r, float x, float y);
    void (*lineTo)(TkWlRenderer *r, float x, float y);
    void (*quadTo)(TkWlRenderer *r, float cx, float cy, float x, float y);
    void (*bezierTo)(TkWlRenderer *r, float c1x, float c1y, float c2x,
		float c2y, float x, float y);
    void (*arc)(TkWlRenderer *r, float cx, float cy, float radius,
		float a0, float a1, int dir);
    void (*rect)(TkWlRenderer *r, float x, float y, float w, float h);
    void (*roundedRect)(TkWlRenderer *r, float x, float y, float w,
		float h, float radius);
    void (*circle)(TkWlRenderer *r, float cx, float cy, float radius);
    void (*closePath)(TkWlRenderer *r);
    void (*pathWinding)(TkWlRenderer *r, int dir);

    /* Paint. */
    void (*fillColor)(TkWlRenderer *r, TkWlColor color);
    void (*strokeColor)(TkWlRenderer *r, TkWlColor color);
    void (*strokeWidth)(TkWlRenderer *r, float width);
    void (*lineCap)(TkWlRenderer *r, int cap);
    void (*lineJoin)(TkWlRenderer *r, int join);
    void (*fillPattern)(TkWlRenderer *r, const TkWlPattern *pattern);
    void (*strokePattern)(TkWlRenderer *r, const TkWlPattern *pattern);
    void (*fillGradient)(TkWlRenderer *r, float sx, float sy, float ex,
		float ey, TkWlColor inner, TkWlColor outer);
    void (*fillImage)(TkWlRenderer *r, float x, float y, float w, float h,
		int image, float alpha);
    void (*compositeOperation)(TkWlRenderer *r, int op);
    void (*shapeAntiAlias)(TkWlRenderer *r, int enabled);
    void (*fill)(TkWlRenderer *r);
    void (*stroke)(TkWlRenderer *r);

    /* Images: RGBA, 8 bits for each component, not premultiplied
     * unless the flags say so. */
    int (*createImage)(TkWlRenderer *r, int width, int height, int flags,
		const unsigned char *rgba);
    void (*deleteImage)(TkWlRenderer *r, int image);
    void (*imageSize)(TkWlRenderer *r, int image, int *width, int *height);

    /* Text. */
    int (*findFont)(TkWlRenderer *r, const char *name);
    int (*createFont)(TkWlRenderer *r, const char *name, const char *path);
    int (*createFontMem)(TkWlRenderer *r, const char *name,
		unsigned char *data, int size, int freeData, int index);
    int (*addFallbackFont)(TkWlRenderer *r, int base, int fallback);
    void (*fontFace)(TkWlRenderer *r, int font);
    void (*fontSize)(TkWlRenderer *r, float size);
    void (*textAlign)(TkWlRenderer *r, int align);
    float (*text)(TkWlRenderer *r, float x, float y, const char *string,
		const char *end);
    float (*textBounds)(TkWlRenderer *r, float x, float y,
		const char *string, const char *end, float *bounds);
    int (*textGlyphPositions)(TkWlRenderer *r, float x, float y,
		const char *string, const char *end,
		TkWlGlyphPosition *positions, int max);
} TkWlRendererProcs;

/*
 * The procedures of a device.  A device has one kind of target and one
 * kind of output on the screen.  The procedures that take a window work
 * on the output of a TkWlWindow (tkWaylandSurface.c).
 */

struct TkWlDevice {
    const char *name;

    /* The connection.  prepare may be NULL. */
    void (*prepare)(void);
    int (*init)(void);
    void (*terminate)(void);

    /* The output of a window: the buffers on its wl_surface. */
    int (*attachWindow)(TkWlWindow *win, TkWlWindow *share);
    void (*detachWindow)(TkWlWindow *win);
    void (*resizeWindow)(TkWlWindow *win, int width, int height);
    void (*makeCurrent)(TkWlWindow *win);
    void (*swapWindow)(TkWlWindow *win);

    /* Renderers: initRenderer sets the data of r, with the NanoVG
     * context of the device. */
    int (*initRenderer)(TkWlRenderer *r, int flags);
    void (*freeRenderer)(TkWlRenderer *r);

    /* Targets.  Coordinates are pixels, y down. */
    TkWlTarget *(*createTarget)(TkWlRenderer *r, int width, int height);
    void (*deleteTarget)(TkWlRenderer *r, TkWlTarget *t);
    int (*bindTarget)(TkWlRenderer *r, TkWlTarget *t);
    void (*clearTarget)(TkWlRenderer *r, TkWlTarget *t, TkWlColor color);
    void (*copyTarget)(TkWlRenderer *r, TkWlTarget *src, int sx, int sy,
		int w, int h, TkWlTarget *dst, int dx, int dy);
    int (*readTarget)(TkWlRenderer *r, TkWlTarget *t, int x, int y, int w,
		int h, unsigned char *rgba);
    int (*imageFromTarget)(TkWlRenderer *r, TkWlTarget *src, int x, int y,
		int w, int h);
    void (*clipMask)(TkWlRenderer *r, TkWlTarget *t, const TkWlRect *rects,
		int count);
    int (*present)(TkWlRenderer *r, TkWlWindow *win, TkWlTarget *t,
		const TkWlRect *damage, int count);
};

struct TkWlRenderer {
    const TkWlRendererProcs *procs;
    void *data;			/* The state of the renderer: a NanoVG
				 * context. */
    void *deviceData;		/* The state of the device for the
				 * renderer. */
    const TkWlDevice *device;	/* The device of the targets. */
    TkWlWindow *owner;		/* The window whose context the renderer
				 * uses, or NULL. */
};

/*
 * The device of the process, and the renderers (tkWaylandRenderNVG.c).
 */

MODULE_SCOPE const TkWlDevice *tkWlDevice;
MODULE_SCOPE const TkWlDevice tkWlGLDevice;
MODULE_SCOPE const TkWlDevice tkWlCPUDevice;
MODULE_SCOPE void	TkWlDevicePrepare(void);
MODULE_SCOPE int	TkWlDeviceInit(void);
MODULE_SCOPE void	TkWlDeviceTerminate(void);
MODULE_SCOPE TkWlRenderer *TkWlCreateRenderer(TkWlWindow *owner, int flags);
MODULE_SCOPE void	TkWlDeleteRenderer(TkWlRenderer *r);

/*
 * The calls, one for each procedure.
 */

#define TkWlRSave(r)			((r)->procs->save(r))
#define TkWlRRestore(r)			((r)->procs->restore(r))
#define TkWlRTranslate(r, x, y)		((r)->procs->translate((r), (x), (y)))
#define TkWlRScale(r, x, y)		((r)->procs->scale((r), (x), (y)))
#define TkWlRScissor(r, x, y, w, h) \
	((r)->procs->scissor((r), (x), (y), (w), (h)))
#define TkWlRBeginPath(r)		((r)->procs->beginPath(r))
#define TkWlRMoveTo(r, x, y)		((r)->procs->moveTo((r), (x), (y)))
#define TkWlRLineTo(r, x, y)		((r)->procs->lineTo((r), (x), (y)))
#define TkWlRArc(r, cx, cy, rad, a0, a1, dir) \
	((r)->procs->arc((r), (cx), (cy), (rad), (a0), (a1), (dir)))
#define TkWlRRect(r, x, y, w, h) \
	((r)->procs->rect((r), (x), (y), (w), (h)))
#define TkWlRRoundedRect(r, x, y, w, h, rad) \
	((r)->procs->roundedRect((r), (x), (y), (w), (h), (rad)))
#define TkWlRFillGradient(r, sx, sy, ex, ey, ic, oc) \
	((r)->procs->fillGradient((r), (sx), (sy), (ex), (ey), (ic), (oc)))
#define TkWlRCreateImage(r, w, h, data) \
	((r)->procs->createImage((r), (w), (h), 0, (data)))
#define TkWlRCreateImageFlags(r, w, h, f, data) \
	((r)->procs->createImage((r), (w), (h), (f), (data)))
#define TkWlRDeleteImage(r, i)		((r)->procs->deleteImage((r), (i)))
#define TkWlRImageSize(r, i, w, h) \
	((r)->procs->imageSize((r), (i), (w), (h)))
#define TkWlRResetTransform(r)		((r)->procs->resetTransform(r))
#define TkWlRRotate(r, a)		((r)->procs->rotate((r), (a)))
#define TkWlRBeginFrame(r, w, h, ratio) \
	((r)->procs->beginFrame((r), (w), (h), (ratio)))
#define TkWlREndFrame(r)		((r)->procs->endFrame(r))
#define TkWlRCancelFrame(r)		((r)->procs->cancelFrame(r))
#define TkWlRQuadTo(r, cx, cy, x, y) \
	((r)->procs->quadTo((r), (cx), (cy), (x), (y)))
#define TkWlRBezierTo(r, c1x, c1y, c2x, c2y, x, y) \
	((r)->procs->bezierTo((r), (c1x), (c1y), (c2x), (c2y), (x), (y)))
#define TkWlRFillImage(r, x, y, w, h, i, a) \
	((r)->procs->fillImage((r), (x), (y), (w), (h), (i), (a)))
#define TkWlRCompositeOperation(r, op) \
	((r)->procs->compositeOperation((r), (op)))
#define TkWlRShapeAntiAlias(r, on)	((r)->procs->shapeAntiAlias((r), (on)))
#define TkWlRCreateFont(r, name, path) \
	((r)->procs->createFont((r), (name), (path)))
#define TkWlRCreateFontMem(r, name, data, size, freeData, index) \
	((r)->procs->createFontMem((r), (name), (data), (size), (freeData), \
	(index)))
#define TkWlRAddFallbackFont(r, base, fb) \
	((r)->procs->addFallbackFont((r), (base), (fb)))
#define TkWlRTextGlyphPositions(r, x, y, s, e, p, n) \
	((r)->procs->textGlyphPositions((r), (x), (y), (s), (e), (p), (n)))

/*
 * The calls of the device of a renderer.
 */

#define TkWlRCreateTarget(r, w, h) \
	((r)->device->createTarget((r), (w), (h)))
#define TkWlRDeleteTarget(r, t)		((r)->device->deleteTarget((r), (t)))
#define TkWlRBindTarget(r, t)		((r)->device->bindTarget((r), (t)))
#define TkWlRClearTarget(r, t, c) \
	((r)->device->clearTarget((r), (t), (c)))
#define TkWlRCopyTarget(r, src, sx, sy, w, h, dst, dx, dy) \
	((r)->device->copyTarget((r), (src), (sx), (sy), (w), (h), (dst), \
	(dx), (dy)))
#define TkWlRReadTarget(r, t, x, y, w, h, rgba) \
	((r)->device->readTarget((r), (t), (x), (y), (w), (h), (rgba)))
#define TkWlRImageFromTarget(r, t, x, y, w, h) \
	((r)->device->imageFromTarget((r), (t), (x), (y), (w), (h)))
#define TkWlRClipMask(r, t, rects, n) \
	((r)->device->clipMask((r), (t), (rects), (n)))
#define TkWlRPresent(r, win, t, damage, n) \
	((r)->device->present((r), (win), (t), (damage), (n)))
#define TkWlRCircle(r, cx, cy, rad) \
	((r)->procs->circle((r), (cx), (cy), (rad)))
#define TkWlRClosePath(r)		((r)->procs->closePath(r))
#define TkWlRPathWinding(r, dir)	((r)->procs->pathWinding((r), (dir)))
#define TkWlRFillColor(r, c)		((r)->procs->fillColor((r), (c)))
#define TkWlRStrokeColor(r, c)		((r)->procs->strokeColor((r), (c)))
#define TkWlRStrokeWidth(r, w)		((r)->procs->strokeWidth((r), (w)))
#define TkWlRLineCap(r, c)		((r)->procs->lineCap((r), (c)))
#define TkWlRLineJoin(r, j)		((r)->procs->lineJoin((r), (j)))
#define TkWlRFillPattern(r, p)		((r)->procs->fillPattern((r), (p)))
#define TkWlRStrokePattern(r, p)	((r)->procs->strokePattern((r), (p)))
#define TkWlRFill(r)			((r)->procs->fill(r))
#define TkWlRStroke(r)			((r)->procs->stroke(r))
#define TkWlRFindFont(r, name)		((r)->procs->findFont((r), (name)))
#define TkWlRFontFace(r, f)		((r)->procs->fontFace((r), (f)))
#define TkWlRFontSize(r, s)		((r)->procs->fontSize((r), (s)))
#define TkWlRTextAlign(r, a)		((r)->procs->textAlign((r), (a)))
#define TkWlRText(r, x, y, s, e) \
	((r)->procs->text((r), (x), (y), (s), (e)))
#define TkWlRTextBounds(r, x, y, s, e, b) \
	((r)->procs->textBounds((r), (x), (y), (s), (e), (b)))

/*
 * Colors, with the arithmetic of NanoVG, so that a renderer gets the same
 * floats from the same bytes.
 */

static inline TkWlColor
TkWlRGBA(
    unsigned char r,
    unsigned char g,
    unsigned char b,
    unsigned char a)
{
    TkWlColor c;

    c.r = r / 255.0f;
    c.g = g / 255.0f;
    c.b = b / 255.0f;
    c.a = a / 255.0f;
    return c;
}

static inline TkWlColor
TkWlRGB(
    unsigned char r,
    unsigned char g,
    unsigned char b)
{
    return TkWlRGBA(r, g, b, 255);
}

#endif /* _TKWAYLANDRENDER */
