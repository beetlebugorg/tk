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
 * The caps and the joins of a stroke, for lineCap and lineJoin.
 */

#define TKWL_BUTT	0
#define TKWL_ROUND	1
#define TKWL_SQUARE	2
#define TKWL_BEVEL	3
#define TKWL_MITER	4

typedef struct TkWlRenderer TkWlRenderer;

typedef struct TkWlRendererProcs {
    const char *name;

    /* State. */
    void (*save)(TkWlRenderer *r);
    void (*restore)(TkWlRenderer *r);
    void (*translate)(TkWlRenderer *r, float x, float y);
    void (*scale)(TkWlRenderer *r, float x, float y);
    void (*scissor)(TkWlRenderer *r, float x, float y, float w, float h);

    /* Paths. */
    void (*beginPath)(TkWlRenderer *r);
    void (*moveTo)(TkWlRenderer *r, float x, float y);
    void (*lineTo)(TkWlRenderer *r, float x, float y);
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
    void (*fill)(TkWlRenderer *r);
    void (*stroke)(TkWlRenderer *r);

    /* Images: RGBA, 8 bits for each component, not premultiplied. */
    int (*createImage)(TkWlRenderer *r, int width, int height,
		const unsigned char *rgba);
    void (*deleteImage)(TkWlRenderer *r, int image);

    /* Text. */
    int (*findFont)(TkWlRenderer *r, const char *name);
    void (*fontFace)(TkWlRenderer *r, int font);
    void (*fontSize)(TkWlRenderer *r, float size);
    void (*textAlign)(TkWlRenderer *r, int align);
    float (*text)(TkWlRenderer *r, float x, float y, const char *string,
		const char *end);
    float (*textBounds)(TkWlRenderer *r, float x, float y,
		const char *string, const char *end, float *bounds);
} TkWlRendererProcs;

struct TkWlRenderer {
    const TkWlRendererProcs *procs;
    void *data;			/* The state of the renderer. */
};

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
	((r)->procs->createImage((r), (w), (h), (data)))
#define TkWlRDeleteImage(r, i)		((r)->procs->deleteImage((r), (i)))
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
