/*
 * tkWaylandRenderCPU.c --
 *
 *	The CPU device of the Wayland port (see tkWaylandRender.h).  It
 *	draws with no GPU, into memory, and puts the result on the screen
 *	in wl_shm buffers.  The environment variable TK_WAYLAND_RENDERER=cpu
 *	chooses it.  Tk also uses it when EGL does not start.
 *
 *	- The renderers: a NanoVG context with a software back end.  NanoVG
 *	  turns each path into triangles: fans for a fill, strips for a
 *	  stroke and for the fringe of a fill, and quads for text.  The back
 *	  end keeps them until the end of the frame, as the GL back end does,
 *	  and then draws them as the GL back end does: a stencil buffer for
 *	  a fill that is not convex, the same fragment program in C, and
 *	  the same blend.  So the CPU device and the GL device give almost
 *	  the same pixels.
 *	- The targets: RGBA pixels with a premultiplied alpha, from the top
 *	  row down, in memory.
 *	- The clip mask: one byte for each pixel of a target.  The back end
 *	  does not draw a pixel with a mask byte of 1.
 *	- The present: a copy of the target into a free wl_shm buffer of the
 *	  window, and a commit with the damage.
 *
 * Copyright © 2026 Jeremy Collins
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#ifndef _GNU_SOURCE
#define _GNU_SOURCE		/* memfd_create, mkostemp. */
#endif
#include "tkInt.h"
#include "tkWaylandInt.h"
#include <math.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "nanovg.h"

#define VG(r)	((NVGcontext *) (r)->data)
#define SURF(t)	((CPUSurface *) (t)->data)

/*
 * The pixels of a target.  mask is NULL, or one byte for each pixel: 1
 * keeps the back end out of the pixel.
 */

#define CPU_DIRTY 8

/*
 * With TK_WAYLAND_DEBUG_FRAME, each present prints the time that the
 * device spent since the last present: in draws, in clip masks, in
 * clears, and in the present itself.
 */

static int frameDebug = -1;
static double frameTimes[4];	/* Draw, mask, clear, present: ms. */

static double
NowMs(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

#define FRAME_DEBUG() (frameDebug < 0 \
	? (frameDebug = getenv("TK_WAYLAND_DEBUG_FRAME") != NULL) \
	: frameDebug)

typedef struct CPUSurface {
    int width, height;
    unsigned char *pixels;
    int (*mask)[4];		/* The clip mask: rectangles x0, y0, x1, */
    int nmask, cmask;		/* y1 that a draw does not touch. */
    int ndirty;			/* Rectangles that changed since the last */
    int dirty[CPU_DIRTY][4];	/* present: x0, y0, x1, y1. */
} CPUSurface;

/*
 *----------------------------------------------------------------------
 *
 * AddDirty --
 *
 *	Note a rectangle of a target that changed.  The present gives the
 *	compositor these rectangles with the damage of Tk: a compositor can
 *	copy only the damaged parts of a wl_shm buffer into its own copy of
 *	the window, so the damage must hold every pixel that changed.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Adds the rectangle to the changed rectangles of the target.  When the
 *	list is full, its rectangles become one rectangle.
 *
 *----------------------------------------------------------------------
 */

static void
AddDirty(
    CPUSurface *s,
    int x0, int y0,
    int x1, int y1)
{
    int i;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->width) x1 = s->width;
    if (y1 > s->height) y1 = s->height;
    if (x1 <= x0 || y1 <= y0) {
	return;
    }
    for (i = 0; i < s->ndirty; i++) {
	int *d = s->dirty[i];

	if (x0 >= d[0] && y0 >= d[1] && x1 <= d[2] && y1 <= d[3]) {
	    return;
	}
    }
    if (s->ndirty == CPU_DIRTY) {
	/* Merge all into one rectangle. */
	for (i = 1; i < CPU_DIRTY; i++) {
	    int *d = s->dirty[i];

	    if (d[0] < s->dirty[0][0]) s->dirty[0][0] = d[0];
	    if (d[1] < s->dirty[0][1]) s->dirty[0][1] = d[1];
	    if (d[2] > s->dirty[0][2]) s->dirty[0][2] = d[2];
	    if (d[3] > s->dirty[0][3]) s->dirty[0][3] = d[3];
	}
	s->ndirty = 1;
    }
    s->dirty[s->ndirty][0] = x0;
    s->dirty[s->ndirty][1] = y0;
    s->dirty[s->ndirty][2] = x1;
    s->dirty[s->ndirty][3] = y1;
    s->ndirty++;
}

/*
 * An image of NanoVG: one byte for each pixel (alpha) or four (RGBA).
 */

typedef struct CPUImage {
    int id;
    int type;			/* NVG_TEXTURE_ALPHA or NVG_TEXTURE_RGBA. */
    int width, height;
    int flags;			/* NVG_IMAGE_*. */
    unsigned char *data;
} CPUImage;

/*
 * The values of the fragment program for one draw, as the GL back end
 * computes them (glnvg__convertPaint).  The matrices are NanoVG
 * transforms: x' = m[0]x + m[2]y + m[4], y' = m[1]x + m[3]y + m[5].
 */

enum { SHADER_GRAD, SHADER_IMAGE, SHADER_SIMPLE, SHADER_TRIS };

typedef struct CPUFrag {
    float scissorMat[6];
    float paintMat[6];
    float inner[4], outer[4];
    float scissorExt[2], scissorScale[2];
    float extent[2];
    float radius, feather, strokeMult, strokeThr;
    int texType, type;
    int solid;			/* A gradient of one color. */
} CPUFrag;

typedef struct CPUBlend {
    int srcRGB, dstRGB, srcAlpha, dstAlpha;
} CPUBlend;

enum { CALL_FILL, CALL_CONVEXFILL, CALL_STROKE, CALL_TRIANGLES };

typedef struct CPUPath {
    int fillOffset, fillCount;
    int strokeOffset, strokeCount;
} CPUPath;

typedef struct CPUCall {
    int type;
    int image;
    int pathOffset, pathCount;
    int triangleOffset, triangleCount;
    int fragOffset;
    CPUBlend blend;
} CPUCall;

/*
 * The back end of one renderer: the images, the draws of the frame, the
 * bound target, and a stencil buffer of the size of the bound target.
 */

typedef struct CPURenderer {
    int flags;			/* TKWL_ANTIALIAS, TKWL_STENCIL_STROKES. */
    float viewW, viewH;		/* The size of the frame in the units of
				 * NanoVG, from NViewport. */
    CPUImage *images;
    int nimages, cimages, nextId;
    CPUCall *calls;
    int ncalls, ccalls;
    CPUPath *paths;
    int npaths, cpaths;
    NVGvertex *verts;
    int nverts, cverts;
    CPUFrag *frags;
    int nfrags, cfrags;
    CPUSurface *bound;
    unsigned char *rowMask;	/* One row of the clip mask, for Triangle. */
    int rowMaskSize;
    unsigned char *stencil;
    size_t stencilSize;
} CPURenderer;

/*
 * The output of a window: a ring of wl_shm buffers.  The compositor
 * reads a buffer until it releases it, so a present takes a buffer that
 * is not busy.  A buffer is made when a present finds no free one, up to
 * CPU_BUFFERS: a present never waits, and never dispatches events (an
 * event can resize or free the target).
 */

#define CPU_BUFFERS 8

#define CPU_STALE 32

typedef struct CPUBuffer {
    struct wl_buffer *buffer;
    unsigned char *data;
    size_t size;
    int width, height;
    int busy;
    int stale;			/* The buffer is stale everywhere. */
    int nstale;			/* Rectangles of the target that changed */
    int staleRects[CPU_STALE][4]; /* since the buffer was last filled. */
} CPUBuffer;

typedef struct CPUOutput {
    CPUBuffer buffers[CPU_BUFFERS];
    int last;			/* The index of the last buffer, or -1. */
    unsigned char *shadow;	/* TK_WAYLAND_DEBUG_SHADOW: what a */
    int shadowW, shadowH;	/* compositor that copies only the damage */
    int frames;			/* has, in RGBA. */
} CPUOutput;

#define OUTPUT(win)	((CPUOutput *) (win)->output)

/*
 * The kinds of a pass over the triangles of a draw, with the stencil
 * test and the stencil operation of the GL back end.
 */

enum { TEST_ALWAYS, TEST_EQUAL0, TEST_NOTEQUAL0 };
enum { OP_KEEP, OP_WRAP, OP_INCR, OP_ZERO };

typedef struct CPUPass {
    int color;			/* Write the color. */
    int test;			/* TEST_*. */
    int op;			/* OP_*: on a pass of the stencil test. */
    int cull;			/* Skip triangles that face back. */
} CPUPass;

static int
Grow(
    void **ptr,
    int *cap,
    int need,
    size_t size)
{
    if (need > *cap) {
	int c = *cap ? *cap : 64;

	while (c < need) {
	    c = (c > INT_MAX / 2) ? need : c * 2;
	}
	*ptr = *ptr ? ckrealloc(*ptr, (size_t) c * size)
		: ckalloc((size_t) c * size);
	*cap = c;
    }
    return 1;
}

static inline float
Clamp01(
    float x)
{
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

static CPUImage *
FindImage(
    CPURenderer *c,
    int id)
{
    int i;

    for (i = 0; i < c->nimages; i++) {
	if (c->images[i].id == id) {
	    return &c->images[i];
	}
    }
    return NULL;
}

/*
 *----------------------------------------------------------------------
 *
 * The NanoVG back end: textures --
 *
 *----------------------------------------------------------------------
 */

static int
NCreate(
    void *uptr)
{
    (void) uptr;
    return 1;
}

static int
NCreateTexture(
    void *uptr,
    int type,
    int w,
    int h,
    int imageFlags,
    const unsigned char *data)
{
    CPURenderer *c = (CPURenderer *) uptr;
    CPUImage *img;
    size_t size = (size_t) w * h * (type == NVG_TEXTURE_RGBA ? 4 : 1);

    if (w <= 0 || h <= 0) {
	return 0;
    }
    Grow((void **) &c->images, &c->cimages, c->nimages + 1, sizeof(CPUImage));
    img = &c->images[c->nimages++];
    img->id = ++c->nextId;
    img->type = type;
    img->width = w;
    img->height = h;
    img->flags = imageFlags;
    img->data = (unsigned char *) attemptckalloc(size);
    if (img->data == NULL) {
	c->nimages--;
	return 0;
    }
    if (data) {
	memcpy(img->data, data, size);
    } else {
	memset(img->data, 0, size);
    }
    return img->id;
}

static int
NDeleteTexture(
    void *uptr,
    int image)
{
    CPURenderer *c = (CPURenderer *) uptr;
    int i;

    for (i = 0; i < c->nimages; i++) {
	if (c->images[i].id == image) {
	    ckfree(c->images[i].data);
	    c->images[i] = c->images[--c->nimages];
	    return 1;
	}
    }
    return 0;
}

/*
 * As in the GL back end, data is the full image: the rows of the
 * rectangle are at the stride of the image.
 */

static int
NUpdateTexture(
    void *uptr,
    int image,
    int x,
    int y,
    int w,
    int h,
    const unsigned char *data)
{
    CPUImage *img = FindImage((CPURenderer *) uptr, image);
    int bpp, j;

    if (img == NULL) {
	return 0;
    }
    bpp = (img->type == NVG_TEXTURE_RGBA) ? 4 : 1;
    if (x < 0) {
	w += x;
	x = 0;
    }
    if (y < 0) {
	h += y;
	y = 0;
    }
    if (x + w > img->width) {
	w = img->width - x;
    }
    if (y + h > img->height) {
	h = img->height - y;
    }
    for (j = 0; j < h; j++) {
	size_t off = ((size_t) (y + j) * img->width + x) * bpp;

	memcpy(img->data + off, data + off, (size_t) w * bpp);
    }
    return 1;
}

static int
NGetTextureSize(
    void *uptr,
    int image,
    int *w,
    int *h)
{
    CPUImage *img = FindImage((CPURenderer *) uptr, image);

    if (img == NULL) {
	return 0;
    }
    *w = img->width;
    *h = img->height;
    return 1;
}

static void
NViewport(
    void *uptr,
    float width,
    float height,
    float devicePixelRatio)
{
    CPURenderer *c = (CPURenderer *) uptr;

    /*
     * The vertices of NanoVG are in the units of the frame (logical
     * pixels).  As the viewport of the GL back end does, the raster
     * scales them to the pixels of the target.
     */

    c->viewW = width;
    c->viewH = height;
    (void) devicePixelRatio;
}

static void
NCancel(
    void *uptr)
{
    CPURenderer *c = (CPURenderer *) uptr;

    c->ncalls = c->npaths = c->nverts = c->nfrags = 0;
}

/*
 *----------------------------------------------------------------------
 *
 * The NanoVG back end: the draws of a frame --
 *
 *	As in the GL back end, a fill, a stroke, or a run of triangles is
 *	kept until the end of the frame: the clip mask of a window comes
 *	after the draws of its frame.
 *
 *----------------------------------------------------------------------
 */

static CPUBlend
ConvertBlend(
    NVGcompositeOperationState op)
{
    CPUBlend b;
    int valid = NVG_ZERO | NVG_ONE | NVG_SRC_COLOR | NVG_ONE_MINUS_SRC_COLOR
	    | NVG_DST_COLOR | NVG_ONE_MINUS_DST_COLOR | NVG_SRC_ALPHA
	    | NVG_ONE_MINUS_SRC_ALPHA | NVG_DST_ALPHA
	    | NVG_ONE_MINUS_DST_ALPHA | NVG_SRC_ALPHA_SATURATE;

    b.srcRGB = op.srcRGB;
    b.dstRGB = op.dstRGB;
    b.srcAlpha = op.srcAlpha;
    b.dstAlpha = op.dstAlpha;
    if (!(b.srcRGB & valid) || !(b.dstRGB & valid) || !(b.srcAlpha & valid)
	    || !(b.dstAlpha & valid)) {
	b.srcRGB = b.srcAlpha = NVG_ONE;
	b.dstRGB = b.dstAlpha = NVG_ONE_MINUS_SRC_ALPHA;
    }
    return b;
}

static int
ConvertPaint(
    CPURenderer *c,
    CPUFrag *frag,
    NVGpaint *paint,
    NVGscissor *scissor,
    float width,
    float fringe,
    float strokeThr)
{
    float inv[6];
    int i;

    memset(frag, 0, sizeof(*frag));
    for (i = 0; i < 3; i++) {
	frag->inner[i] = paint->innerColor.rgba[i] * paint->innerColor.a;
	frag->outer[i] = paint->outerColor.rgba[i] * paint->outerColor.a;
    }
    frag->inner[3] = paint->innerColor.a;
    frag->outer[3] = paint->outerColor.a;
    if (scissor->extent[0] < -0.5f || scissor->extent[1] < -0.5f) {
	frag->scissorExt[0] = frag->scissorExt[1] = 1.0f;
	frag->scissorScale[0] = frag->scissorScale[1] = 1.0f;
    } else {
	nvgTransformInverse(frag->scissorMat, scissor->xform);
	frag->scissorExt[0] = scissor->extent[0];
	frag->scissorExt[1] = scissor->extent[1];
	frag->scissorScale[0] = sqrtf(scissor->xform[0] * scissor->xform[0]
		+ scissor->xform[2] * scissor->xform[2]) / fringe;
	frag->scissorScale[1] = sqrtf(scissor->xform[1] * scissor->xform[1]
		+ scissor->xform[3] * scissor->xform[3]) / fringe;
    }
    frag->extent[0] = paint->extent[0];
    frag->extent[1] = paint->extent[1];
    frag->strokeMult = (width * 0.5f + fringe * 0.5f) / fringe;
    frag->strokeThr = strokeThr;
    if (paint->image != 0) {
	CPUImage *img = FindImage(c, paint->image);

	if (img == NULL) {
	    return 0;
	}
	if (img->flags & NVG_IMAGE_FLIPY) {
	    float m1[6], m2[6];

	    nvgTransformTranslate(m1, 0.0f, frag->extent[1] * 0.5f);
	    nvgTransformMultiply(m1, paint->xform);
	    nvgTransformScale(m2, 1.0f, -1.0f);
	    nvgTransformMultiply(m2, m1);
	    nvgTransformTranslate(m1, 0.0f, -frag->extent[1] * 0.5f);
	    nvgTransformMultiply(m1, m2);
	    nvgTransformInverse(inv, m1);
	} else {
	    nvgTransformInverse(inv, paint->xform);
	}
	frag->type = SHADER_IMAGE;
	if (img->type == NVG_TEXTURE_RGBA) {
	    frag->texType = (img->flags & NVG_IMAGE_PREMULTIPLIED) ? 0 : 1;
	} else {
	    frag->texType = 2;
	}
    } else {
	frag->type = SHADER_GRAD;
	frag->solid = memcmp(frag->inner, frag->outer,
		sizeof(frag->inner)) == 0;
	frag->radius = paint->radius;
	frag->feather = paint->feather;
	nvgTransformInverse(inv, paint->xform);
    }
    memcpy(frag->paintMat, inv, sizeof(inv));
    return 1;
}

static CPUCall *
AllocCall(
    CPURenderer *c)
{
    CPUCall *call;

    Grow((void **) &c->calls, &c->ccalls, c->ncalls + 1, sizeof(CPUCall));
    call = &c->calls[c->ncalls++];
    memset(call, 0, sizeof(CPUCall));
    return call;
}

static int
AllocPaths(
    CPURenderer *c,
    int n)
{
    int off = c->npaths;

    Grow((void **) &c->paths, &c->cpaths, c->npaths + n, sizeof(CPUPath));
    c->npaths += n;
    return off;
}

static int
AllocVerts(
    CPURenderer *c,
    int n)
{
    int off = c->nverts;

    Grow((void **) &c->verts, &c->cverts, c->nverts + n, sizeof(NVGvertex));
    c->nverts += n;
    return off;
}

static int
AllocFrags(
    CPURenderer *c,
    int n)
{
    int off = c->nfrags;

    Grow((void **) &c->frags, &c->cfrags, c->nfrags + n, sizeof(CPUFrag));
    c->nfrags += n;
    return off;
}

/*
 * Copy the vertices of the paths of a draw into the vertices of the
 * frame.
 */

static int
CopyPaths(
    CPURenderer *c,
    CPUCall *call,
    const NVGpath *paths,
    int npaths,
    int withFill)
{
    int i, n = 0, off;

    for (i = 0; i < npaths; i++) {
	n += (withFill ? paths[i].nfill : 0) + paths[i].nstroke;
    }
    call->pathOffset = AllocPaths(c, npaths);
    call->pathCount = npaths;
    off = AllocVerts(c, n);
    for (i = 0; i < npaths; i++) {
	CPUPath *copy = &c->paths[call->pathOffset + i];
	const NVGpath *path = &paths[i];

	memset(copy, 0, sizeof(CPUPath));
	if (withFill && path->nfill > 0) {
	    copy->fillOffset = off;
	    copy->fillCount = path->nfill;
	    memcpy(&c->verts[off], path->fill, sizeof(NVGvertex) * path->nfill);
	    off += path->nfill;
	}
	if (path->nstroke > 0) {
	    copy->strokeOffset = off;
	    copy->strokeCount = path->nstroke;
	    memcpy(&c->verts[off], path->stroke,
		    sizeof(NVGvertex) * path->nstroke);
	    off += path->nstroke;
	}
    }
    return 1;
}

static void
SetVertex(
    NVGvertex *v,
    float x,
    float y,
    float u,
    float t)
{
    v->x = x;
    v->y = y;
    v->u = u;
    v->v = t;
}

static void
NFill(
    void *uptr,
    NVGpaint *paint,
    NVGcompositeOperationState op,
    NVGscissor *scissor,
    float fringe,
    const float *bounds,
    const NVGpath *paths,
    int npaths)
{
    CPURenderer *c = (CPURenderer *) uptr;
    CPUCall *call = AllocCall(c);

    call->type = CALL_FILL;
    call->image = paint->image;
    call->blend = ConvertBlend(op);
    if (npaths == 1 && paths[0].convex) {
	call->type = CALL_CONVEXFILL;
    }
    CopyPaths(c, call, paths, npaths, 1);
    if (call->type == CALL_FILL) {
	NVGvertex *quad;
	CPUFrag *frag;

	call->triangleOffset = AllocVerts(c, 4);
	call->triangleCount = 4;
	quad = &c->verts[call->triangleOffset];
	SetVertex(&quad[0], bounds[2], bounds[3], 0.5f, 1.0f);
	SetVertex(&quad[1], bounds[2], bounds[1], 0.5f, 1.0f);
	SetVertex(&quad[2], bounds[0], bounds[3], 0.5f, 1.0f);
	SetVertex(&quad[3], bounds[0], bounds[1], 0.5f, 1.0f);
	call->fragOffset = AllocFrags(c, 2);
	frag = &c->frags[call->fragOffset];
	memset(frag, 0, sizeof(*frag));
	frag->strokeThr = -1.0f;
	frag->type = SHADER_SIMPLE;
	if (!ConvertPaint(c, &c->frags[call->fragOffset + 1], paint, scissor,
		fringe, fringe, -1.0f)) {
	    c->ncalls--;
	}
    } else {
	call->fragOffset = AllocFrags(c, 1);
	if (!ConvertPaint(c, &c->frags[call->fragOffset], paint, scissor,
		fringe, fringe, -1.0f)) {
	    c->ncalls--;
	}
    }
}

static void
NStroke(
    void *uptr,
    NVGpaint *paint,
    NVGcompositeOperationState op,
    NVGscissor *scissor,
    float fringe,
    float strokeWidth,
    const NVGpath *paths,
    int npaths)
{
    CPURenderer *c = (CPURenderer *) uptr;
    CPUCall *call = AllocCall(c);
    int ok;

    call->type = CALL_STROKE;
    call->image = paint->image;
    call->blend = ConvertBlend(op);
    CopyPaths(c, call, paths, npaths, 0);
    if (c->flags & TKWL_STENCIL_STROKES) {
	call->fragOffset = AllocFrags(c, 2);
	ok = ConvertPaint(c, &c->frags[call->fragOffset], paint, scissor,
		strokeWidth, fringe, -1.0f)
		&& ConvertPaint(c, &c->frags[call->fragOffset + 1], paint,
		scissor, strokeWidth, fringe, 1.0f - 0.5f / 255.0f);
    } else {
	call->fragOffset = AllocFrags(c, 1);
	ok = ConvertPaint(c, &c->frags[call->fragOffset], paint, scissor,
		strokeWidth, fringe, -1.0f);
    }
    if (!ok) {
	c->ncalls--;
    }
}

static void
NTriangles(
    void *uptr,
    NVGpaint *paint,
    NVGcompositeOperationState op,
    NVGscissor *scissor,
    const NVGvertex *verts,
    int nverts,
    float fringe)
{
    CPURenderer *c = (CPURenderer *) uptr;
    CPUCall *call = AllocCall(c);

    call->type = CALL_TRIANGLES;
    call->image = paint->image;
    call->blend = ConvertBlend(op);
    call->triangleOffset = AllocVerts(c, nverts);
    call->triangleCount = nverts;
    memcpy(&c->verts[call->triangleOffset], verts, sizeof(NVGvertex) * nverts);
    call->fragOffset = AllocFrags(c, 1);
    if (!ConvertPaint(c, &c->frags[call->fragOffset], paint, scissor, 1.0f,
	    fringe, -1.0f)) {
	c->ncalls--;
	return;
    }
    c->frags[call->fragOffset].type = SHADER_TRIS;
}

/*
 *----------------------------------------------------------------------
 *
 * The NanoVG back end: the rasterizer --
 *
 *	A pixel belongs to a triangle if its center is inside, with the
 *	top-left rule of GL for a center on an edge.  The texture
 *	coordinates are interpolated over the triangle.  The fragment
 *	program and the blend are the ones of nanovg_gl.h, in floats.
 *
 *----------------------------------------------------------------------
 */

static void
Sample(
    const CPUImage *img,
    float s,
    float t,
    float out[4])
{
    int nearest = (img->flags & NVG_IMAGE_NEAREST) != 0;
    int bpp = (img->type == NVG_TEXTURE_RGBA) ? 4 : 1;
    float x = s * img->width - 0.5f, y = t * img->height - 0.5f;
    int x0, y0, i, k;
    float fx, fy;
    int xs[2], ys[2];

    if (nearest) {
	x += 0.5f;
	y += 0.5f;
	x0 = (int) floorf(x);
	y0 = (int) floorf(y);
	fx = fy = 0.0f;
    } else {
	x0 = (int) floorf(x);
	y0 = (int) floorf(y);
	fx = x - x0;
	fy = y - y0;
    }
    for (i = 0; i < 2; i++) {
	int xi = x0 + i, yi = y0 + i;

	if (img->flags & NVG_IMAGE_REPEATX) {
	    xi %= img->width;
	    if (xi < 0) {
		xi += img->width;
	    }
	} else {
	    xi = xi < 0 ? 0 : xi >= img->width ? img->width - 1 : xi;
	}
	if (img->flags & NVG_IMAGE_REPEATY) {
	    yi %= img->height;
	    if (yi < 0) {
		yi += img->height;
	    }
	} else {
	    yi = yi < 0 ? 0 : yi >= img->height ? img->height - 1 : yi;
	}
	xs[i] = xi;
	ys[i] = yi;
    }
    for (k = 0; k < 4; k++) {
	out[k] = 0.0f;
    }
    for (i = 0; i < 4; i++) {
	float w = ((i & 1) ? fx : 1.0f - fx) * ((i & 2) ? fy : 1.0f - fy);
	const unsigned char *p;

	if (w == 0.0f) {
	    continue;
	}
	p = img->data + ((size_t) ys[i >> 1] * img->width + xs[i & 1]) * bpp;
	if (bpp == 4) {
	    for (k = 0; k < 4; k++) {
		out[k] += w * p[k] / 255.0f;
	    }
	} else {
	    out[0] += w * p[0] / 255.0f;
	}
    }
    if (bpp == 1) {
	out[1] = out[2] = out[3] = 0.0f;
    }
}

static float
SdRoundRect(
    float px,
    float py,
    float ex,
    float ey,
    float rad)
{
    float dx = fabsf(px) - (ex - rad), dy = fabsf(py) - (ey - rad);
    float mx = dx > 0.0f ? dx : 0.0f, my = dy > 0.0f ? dy : 0.0f;
    float inside = dx > dy ? dx : dy;

    return (inside < 0.0f ? inside : 0.0f) + sqrtf(mx * mx + my * my) - rad;
}

static void
TexColor(
    const CPUImage *img,
    int texType,
    float s,
    float t,
    float color[4])
{
    if (img == NULL) {
	color[0] = color[1] = color[2] = color[3] = 0.0f;
	return;
    }
    Sample(img, s, t, color);
    if (texType == 1) {
	color[0] *= color[3];
	color[1] *= color[3];
	color[2] *= color[3];
    } else if (texType == 2) {
	color[1] = color[2] = color[3] = color[0];
    }
}

/*
 * The fragment program.  Gives 0 for a discard, else 1 and the
 * premultiplied color.
 */

static int
Shade(
    int edgeAA,
    const CPUFrag *f,
    const CPUImage *img,
    float px,
    float py,
    float u,
    float v,
    float out[4])
{
    float sx, sy, scissor, strokeAlpha = 1.0f, m;
    int k;

    sx = fabsf(f->scissorMat[0] * px + f->scissorMat[2] * py
	    + f->scissorMat[4]) - f->scissorExt[0];
    sy = fabsf(f->scissorMat[1] * px + f->scissorMat[3] * py
	    + f->scissorMat[5]) - f->scissorExt[1];
    scissor = Clamp01(0.5f - sx * f->scissorScale[0])
	    * Clamp01(0.5f - sy * f->scissorScale[1]);
    if (edgeAA) {
	float a = (1.0f - fabsf(u * 2.0f - 1.0f)) * f->strokeMult;

	strokeAlpha = (a < 1.0f ? a : 1.0f) * (v < 1.0f ? v : 1.0f);
	if (strokeAlpha < f->strokeThr) {
	    return 0;
	}
    }
    switch (f->type) {
    case SHADER_GRAD: {
	float tx, ty, d;

	if (f->solid) {
	    m = strokeAlpha * scissor;
	    for (k = 0; k < 4; k++) {
		out[k] = f->inner[k] * m;
	    }
	    break;
	}
	tx = f->paintMat[0] * px + f->paintMat[2] * py + f->paintMat[4];
	ty = f->paintMat[1] * px + f->paintMat[3] * py + f->paintMat[5];
	d = f->feather != 0.0f
		? Clamp01((SdRoundRect(tx, ty, f->extent[0], f->extent[1],
		f->radius) + f->feather * 0.5f) / f->feather)
		: (SdRoundRect(tx, ty, f->extent[0], f->extent[1],
		f->radius) > 0.0f ? 1.0f : 0.0f);

	m = strokeAlpha * scissor;
	for (k = 0; k < 4; k++) {
	    out[k] = (f->inner[k] + (f->outer[k] - f->inner[k]) * d) * m;
	}
	break;
    }
    case SHADER_IMAGE: {
	float tx = f->paintMat[0] * px + f->paintMat[2] * py + f->paintMat[4];
	float ty = f->paintMat[1] * px + f->paintMat[3] * py + f->paintMat[5];

	TexColor(img, f->texType, tx / f->extent[0], ty / f->extent[1], out);
	m = strokeAlpha * scissor;
	for (k = 0; k < 4; k++) {
	    out[k] *= f->inner[k] * m;
	}
	break;
    }
    case SHADER_SIMPLE:
	out[0] = out[1] = out[2] = out[3] = 1.0f;
	break;
    default:
	TexColor(img, f->texType, u, v, out);
	for (k = 0; k < 4; k++) {
	    out[k] *= scissor * f->inner[k];
	}
	break;
    }
    return 1;
}

static float
Factor(
    int factor,
    int channel,
    const float src[4],
    const float dst[4])
{
    switch (factor) {
    case NVG_ZERO:			return 0.0f;
    case NVG_ONE:			return 1.0f;
    case NVG_SRC_COLOR:			return src[channel];
    case NVG_ONE_MINUS_SRC_COLOR:	return 1.0f - src[channel];
    case NVG_DST_COLOR:			return dst[channel];
    case NVG_ONE_MINUS_DST_COLOR:	return 1.0f - dst[channel];
    case NVG_SRC_ALPHA:			return src[3];
    case NVG_ONE_MINUS_SRC_ALPHA:	return 1.0f - src[3];
    case NVG_DST_ALPHA:			return dst[3];
    case NVG_ONE_MINUS_DST_ALPHA:	return 1.0f - dst[3];
    case NVG_SRC_ALPHA_SATURATE:
	if (channel == 3) {
	    return 1.0f;
	} else {
	    float a = 1.0f - dst[3];

	    return src[3] < a ? src[3] : a;
	}
    }
    return 0.0f;
}

static void
Blend(
    const CPUBlend *b,
    const float src[4],
    unsigned char *p)
{
    float dst[4], r;
    int k;

    if (b->srcRGB == NVG_ONE && b->dstRGB == NVG_ONE_MINUS_SRC_ALPHA
	    && b->srcAlpha == NVG_ONE
	    && b->dstAlpha == NVG_ONE_MINUS_SRC_ALPHA) {
	/* Source over, premultiplied: the blend of almost every draw. */
	float ia = 1.0f - Clamp01(src[3]);

	for (k = 0; k < 4; k++) {
	    r = src[k] * 255.0f + p[k] * ia;
	    p[k] = (unsigned char) (r > 255.0f ? 255.0f
		    : r < 0.0f ? 0.0f : r + 0.5f);
	}
	return;
    }
    for (k = 0; k < 4; k++) {
	dst[k] = p[k] / 255.0f;
    }
    for (k = 0; k < 4; k++) {
	int sf = (k == 3) ? b->srcAlpha : b->srcRGB;
	int df = (k == 3) ? b->dstAlpha : b->dstRGB;

	r = src[k] * Factor(sf, k, src, dst) + dst[k] * Factor(df, k, src, dst);
	p[k] = (unsigned char) (Clamp01(r) * 255.0f + 0.5f);
    }
}

typedef struct Raster {
    CPURenderer *c;
    CPUSurface *s;
    const CPUFrag *frag;
    const CPUImage *img;
    const CPUBlend *blend;
    const CPUPass *pass;
    int bx0, by0, bx1, by1;	/* Box of the pixels written, if bx1 > bx0. */
    int sy0, sy1;		/* Rows of the stencil written, if sy1 > sy0. */
} Raster;

static inline int
TopLeft(
    float dx,
    float dy)
{
    return (dy == 0.0f && dx > 0.0f) || dy < 0.0f;
}

static void
Triangle(
    Raster *ra,
    const NVGvertex *ia,
    const NVGvertex *ib,
    const NVGvertex *ic)
{
    CPUSurface *s = ra->s;
    NVGvertex sa = *ia, sb = *ib, sc = *ic;
    const NVGvertex *a = &sa, *b = &sb, *v2 = &sc;
    const NVGvertex *p0 = a, *p1 = b, *p2 = v2;
    double cross;
    int front, x0, x1, y0, y1, x, y;
    int edgeAA = (ra->c->flags & TKWL_ANTIALIAS) != 0;
    int tl0, tl1, tl2, needShade, constant, opaque = 0;
    uint32_t packed = 0;
    float ccol[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    double area;
    float sx = 1.0f, sy = 1.0f;

    /*
     * Scale the vertices from the units of the frame to the pixels of
     * the target, as the GL viewport does.  The fragment program gets
     * the position in the units of the frame, as the GL back end does.
     */

    if (ra->c->viewW > 0.0f && ra->c->viewH > 0.0f) {
	sx = (float) s->width / ra->c->viewW;
	sy = (float) s->height / ra->c->viewH;
	sa.x *= sx; sa.y *= sy;
	sb.x *= sx; sb.y *= sy;
	sc.x *= sx; sc.y *= sy;
    }

    /*
     * Snap the vertices to 1/256 of a pixel, as GL rasterizers do.  Then
     * the edges that two triangles share are the same, whatever the
     * order of the points.
     */

    sa.x = roundf(sa.x * 256.0f) / 256.0f;
    sa.y = roundf(sa.y * 256.0f) / 256.0f;
    sb.x = roundf(sb.x * 256.0f) / 256.0f;
    sb.y = roundf(sb.y * 256.0f) / 256.0f;
    sc.x = roundf(sc.x * 256.0f) / 256.0f;
    sc.y = roundf(sc.y * 256.0f) / 256.0f;
    cross = ((double) b->x - a->x) * ((double) v2->y - a->y)
	    - ((double) b->y - a->y) * ((double) v2->x - a->x);

    if (cross == 0.0 || !isfinite(cross)) {
	return;
    }

    /*
     * The y axis of NanoVG points down and the one of GL points up: a
     * triangle that faces front in GL (counterclockwise) has a negative
     * cross product here.
     */

    front = cross < 0.0;
    if (ra->pass->cull && !front) {
	return;
    }
    if (cross < 0.0) {
	const NVGvertex *t = p1;

	p1 = p2;
	p2 = t;
	cross = -cross;
    }
    area = cross;
    x0 = (int) floorf(fminf(p0->x, fminf(p1->x, p2->x)));
    x1 = (int) ceilf(fmaxf(p0->x, fmaxf(p1->x, p2->x)));
    y0 = (int) floorf(fminf(p0->y, fminf(p1->y, p2->y)));
    y1 = (int) ceilf(fmaxf(p0->y, fmaxf(p1->y, p2->y)));
    if (x0 < 0) {
	x0 = 0;
    }
    if (y0 < 0) {
	y0 = 0;
    }
    if (x1 > s->width) {
	x1 = s->width;
    }
    if (y1 > s->height) {
	y1 = s->height;
    }
    tl0 = TopLeft(p2->x - p1->x, p2->y - p1->y);
    tl1 = TopLeft(p0->x - p2->x, p0->y - p2->y);
    tl2 = TopLeft(p1->x - p0->x, p1->y - p0->y);
    if (x1 <= x0 || y1 <= y0) {
	return;
    }
    if (s->nmask > 0 && ra->c->rowMaskSize < s->width) {
	ra->c->rowMask = (unsigned char *) ckrealloc(ra->c->rowMask,
		s->width);
	ra->c->rowMaskSize = s->width;
    }

    /*
     * A paint of one color, with no scissor and the same u and v at the
     * three vertices, gives the same color at each pixel: shade it once.
     */

    {
	const CPUFrag *f = ra->frag;

	needShade = ra->pass->color || f->strokeThr > -1.0f;
	constant = needShade && f->type == SHADER_GRAD && f->solid
		&& f->scissorMat[0] == 0.0f && f->scissorMat[1] == 0.0f
		&& f->scissorMat[2] == 0.0f && f->scissorMat[3] == 0.0f
		&& f->scissorMat[4] == 0.0f && f->scissorMat[5] == 0.0f
		&& (!edgeAA || (p0->u == p1->u && p1->u == p2->u
		&& p0->v == p1->v && p1->v == p2->v));
	if (constant && !Shade(edgeAA, f, ra->img, 0.0f, 0.0f, p0->u, p0->v,
		ccol)) {
	    return;
	}

	/*
	 * An opaque color with the blend "source over", and no stencil:
	 * write the pixels.
	 */

	opaque = constant && ra->pass->color && ra->pass->test == TEST_ALWAYS
		&& ra->pass->op == OP_KEEP && ccol[3] >= 1.0f
		&& ra->blend->srcRGB == NVG_ONE
		&& ra->blend->dstRGB == NVG_ONE_MINUS_SRC_ALPHA
		&& ra->blend->srcAlpha == NVG_ONE
		&& ra->blend->dstAlpha == NVG_ONE_MINUS_SRC_ALPHA;
	if (opaque) {
	    unsigned char px[4];

	    Blend(ra->blend, ccol, px);
	    memcpy(&packed, px, 4);
	}
    }

#define EDGE(pa, pb, px, py) \
	(((double) (pb)->x - (pa)->x) * ((py) - (pa)->y) \
	- ((double) (pb)->y - (pa)->y) * ((px) - (pa)->x))
#define INSIDE(xx, py) \
	(e = EDGE(p1, p2, (xx) + 0.5, py), (e > 0.0 || (e == 0.0 && tl0)) \
	&& (e = EDGE(p2, p0, (xx) + 0.5, py), (e > 0.0 || (e == 0.0 && tl1))) \
	&& (e = EDGE(p0, p1, (xx) + 0.5, py), (e > 0.0 || (e == 0.0 && tl2))))

    for (y = y0; y < y1; y++) {
	double py = y + 0.5, e, lo = x0, hi = x1;
	unsigned char *rowMask = NULL;
	int m, xs, xe;

	/*
	 * The span of the row: each edge is linear in x, so solve for its
	 * zero, then move the ends by the exact test.
	 */

	{
	    const NVGvertex *ea[3] = {p1, p2, p0}, *eb[3] = {p2, p0, p1};

	    for (m = 0; m < 3; m++) {
		double dy = (double) eb[m]->y - ea[m]->y;
		double c0 = ((double) eb[m]->x - ea[m]->x) * (py - ea[m]->y);

		/* e(px) = c0 - dy * (px - ax). */
		if (dy == 0.0) {
		    if (c0 < 0.0) {
			lo = hi;
		    }
		} else {
		    double z = ea[m]->x + c0 / dy - 0.5;

		    if (dy < 0.0) {
			if (z > lo) lo = z;
		    } else {
			if (z + 1.0 < hi) hi = z + 1.0;
		    }
		}
	    }
	}
	if (lo >= hi) {
	    xs = xe = x0;
	} else {
	    xs = (int) floor(lo);
	    xe = (int) ceil(hi);
	    if (xs < x0) xs = x0;
	    if (xe > x1) xe = x1;
	}
	while (xs < xe && !INSIDE(xs, py)) {
	    xs++;
	}
	while (xe > xs && !INSIDE(xe - 1, py)) {
	    xe--;
	}
	while (xs > x0 && INSIDE(xs - 1, py)) {
	    xs--;
	}
	while (xe < x1 && INSIDE(xe, py)) {
	    xe++;
	}
	if (xs >= xe) {
	    continue;
	}

	/* The pixels of this row in the clip mask. */
	for (m = 0; m < s->nmask; m++) {
	    const int *mr = s->mask[m];
	    int a, b;

	    if (y < mr[1] || y >= mr[3] || mr[2] <= xs || mr[0] >= xe) {
		continue;
	    }
	    if (rowMask == NULL) {
		rowMask = ra->c->rowMask;
		memset(rowMask + xs, 0, xe - xs);
	    }
	    a = mr[0] > xs ? mr[0] : xs;
	    b = mr[2] < xe ? mr[2] : xe;
	    memset(rowMask + a, 1, b - a);
	}

	if (opaque) {
	    uint32_t *dp = (uint32_t *) s->pixels + (size_t) y * s->width;

	    for (x = xs; x < xe; x++) {
		if (!rowMask || !rowMask[x]) {
		    dp[x] = packed;
		}
	    }
	    if (ra->bx1 <= ra->bx0) {
		ra->bx0 = xs;
		ra->by0 = y;
		ra->bx1 = xe;
		ra->by1 = y + 1;
	    } else {
		if (xs < ra->bx0) ra->bx0 = xs;
		if (y < ra->by0) ra->by0 = y;
		if (xe > ra->bx1) ra->bx1 = xe;
		if (y >= ra->by1) ra->by1 = y + 1;
	    }
	    continue;
	}
	for (x = xs; x < xe; x++) {
	    double px = x + 0.5;
	    size_t i = (size_t) y * s->width + x;
	    unsigned char *st;
	    float colBuf[4];
	    const float *col = ccol;

	    if (rowMask && rowMask[x]) {
		continue;
	    }
	    if (needShade && !constant) {
		double e0 = EDGE(p1, p2, px, py);
		double e1 = EDGE(p2, p0, px, py);
		double e2 = EDGE(p0, p1, px, py);
		double l0 = e0 / area, l1 = e1 / area, l2 = e2 / area;
		double u = l0 * p0->u + l1 * p1->u + l2 * p2->u;
		double v = l0 * p0->v + l1 * p1->v + l2 * p2->v;

		if (!Shade(edgeAA, ra->frag, ra->img, (float) px / sx,
			(float) py / sy,
			(float) u, (float) v, colBuf)) {
		    continue;
		}
		col = colBuf;
	    }
	    st = &ra->c->stencil[i];
	    if ((ra->pass->test == TEST_EQUAL0 && *st != 0)
		    || (ra->pass->test == TEST_NOTEQUAL0 && *st == 0)) {
		continue;
	    }
	    if (ra->pass->op != OP_KEEP) {
		if (ra->sy1 <= ra->sy0) {
		    ra->sy0 = y;
		    ra->sy1 = y + 1;
		} else if (y >= ra->sy1) {
		    ra->sy1 = y + 1;
		} else if (y < ra->sy0) {
		    ra->sy0 = y;
		}
	    }
	    switch (ra->pass->op) {
	    case OP_WRAP:
		*st = (unsigned char) (*st + (front ? 1 : -1));
		break;
	    case OP_INCR:
		if (*st < 255) {
		    (*st)++;
		}
		break;
	    case OP_ZERO:
		*st = 0;
		break;
	    }
	    if (ra->pass->color) {
		Blend(ra->blend, col, s->pixels + i * 4);
		if (ra->bx1 <= ra->bx0) {
		    ra->bx0 = x;
		    ra->by0 = y;
		    ra->bx1 = x + 1;
		    ra->by1 = y + 1;
		} else {
		    if (x < ra->bx0) ra->bx0 = x;
		    if (y < ra->by0) ra->by0 = y;
		    if (x >= ra->bx1) ra->bx1 = x + 1;
		    if (y >= ra->by1) ra->by1 = y + 1;
		}
	    }
	}
    }
#undef INSIDE
#undef EDGE
}

enum { PRIM_TRIANGLES, PRIM_STRIP, PRIM_FAN };

static void
DrawArrays(
    Raster *ra,
    int prim,
    const NVGvertex *v,
    int n)
{
    int i;

    switch (prim) {
    case PRIM_TRIANGLES:
	for (i = 0; i + 2 < n; i += 3) {
	    Triangle(ra, &v[i], &v[i + 1], &v[i + 2]);
	}
	break;
    case PRIM_STRIP:
	for (i = 0; i + 2 < n; i++) {
	    if (i & 1) {
		Triangle(ra, &v[i + 1], &v[i], &v[i + 2]);
	    } else {
		Triangle(ra, &v[i], &v[i + 1], &v[i + 2]);
	    }
	}
	break;
    case PRIM_FAN:
	for (i = 1; i + 1 < n; i++) {
	    Triangle(ra, &v[0], &v[i], &v[i + 1]);
	}
	break;
    }
}

static void
RunCall(
    CPURenderer *c,
    CPUSurface *s,
    CPUCall *call)
{
    static const CPUPass fillStencil = {0, TEST_ALWAYS, OP_WRAP, 0};
    static const CPUPass fillFringe = {1, TEST_EQUAL0, OP_KEEP, 1};
    static const CPUPass fillCover = {1, TEST_NOTEQUAL0, OP_ZERO, 1};
    static const CPUPass plain = {1, TEST_ALWAYS, OP_KEEP, 1};
    static const CPUPass strokeBase = {1, TEST_EQUAL0, OP_INCR, 1};
    static const CPUPass strokeAA = {1, TEST_EQUAL0, OP_KEEP, 1};
    static const CPUPass strokeClear = {0, TEST_ALWAYS, OP_ZERO, 1};
    CPUPath *paths = &c->paths[call->pathOffset];
    Raster ra;
    int i;

    ra.c = c;
    ra.s = s;
    ra.bx0 = ra.by0 = ra.bx1 = ra.by1 = 0;
    ra.sy0 = ra.sy1 = 0;
    ra.blend = &call->blend;
    ra.img = call->image ? FindImage(c, call->image) : NULL;
    ra.frag = &c->frags[call->fragOffset];
    switch (call->type) {
    case CALL_FILL:
	ra.pass = &fillStencil;
	for (i = 0; i < call->pathCount; i++) {
	    DrawArrays(&ra, PRIM_FAN, &c->verts[paths[i].fillOffset],
		    paths[i].fillCount);
	}
	ra.frag = &c->frags[call->fragOffset + 1];
	if (c->flags & TKWL_ANTIALIAS) {
	    ra.pass = &fillFringe;
	    for (i = 0; i < call->pathCount; i++) {
		DrawArrays(&ra, PRIM_STRIP, &c->verts[paths[i].strokeOffset],
			paths[i].strokeCount);
	    }
	}
	ra.pass = &fillCover;
	DrawArrays(&ra, PRIM_STRIP, &c->verts[call->triangleOffset],
		call->triangleCount);
	break;
    case CALL_CONVEXFILL:
	ra.pass = &plain;
	for (i = 0; i < call->pathCount; i++) {
	    DrawArrays(&ra, PRIM_FAN, &c->verts[paths[i].fillOffset],
		    paths[i].fillCount);
	    DrawArrays(&ra, PRIM_STRIP, &c->verts[paths[i].strokeOffset],
		    paths[i].strokeCount);
	}
	break;
    case CALL_STROKE:
	if (c->flags & TKWL_STENCIL_STROKES) {
	    ra.frag = &c->frags[call->fragOffset + 1];
	    ra.pass = &strokeBase;
	    for (i = 0; i < call->pathCount; i++) {
		DrawArrays(&ra, PRIM_STRIP, &c->verts[paths[i].strokeOffset],
			paths[i].strokeCount);
	    }
	    ra.frag = &c->frags[call->fragOffset];
	    ra.pass = &strokeAA;
	    for (i = 0; i < call->pathCount; i++) {
		DrawArrays(&ra, PRIM_STRIP, &c->verts[paths[i].strokeOffset],
			paths[i].strokeCount);
	    }
	    ra.pass = &strokeClear;
	    for (i = 0; i < call->pathCount; i++) {
		DrawArrays(&ra, PRIM_STRIP, &c->verts[paths[i].strokeOffset],
			paths[i].strokeCount);
	    }
	} else {
	    ra.pass = &plain;
	    for (i = 0; i < call->pathCount; i++) {
		DrawArrays(&ra, PRIM_STRIP, &c->verts[paths[i].strokeOffset],
			paths[i].strokeCount);
	    }
	}
	break;
    case CALL_TRIANGLES:
	ra.pass = &plain;
	DrawArrays(&ra, PRIM_TRIANGLES, &c->verts[call->triangleOffset],
		call->triangleCount);
	break;
    }
    if (ra.bx1 > ra.bx0) {
	AddDirty(s, ra.bx0, ra.by0, ra.bx1, ra.by1);
    }

    /*
     * The passes of a draw leave the stencil at 0, as NanoVG needs, but
     * only where all of them reach the same pixels.  A pixel that one
     * pass skips (a discard of the shader) can keep a count, and the
     * next draw then loses it.  Set the rows that the draw wrote to 0.
     */

    if (ra.sy1 > ra.sy0) {
	memset(c->stencil + (size_t) ra.sy0 * s->width, 0,
		(size_t) (ra.sy1 - ra.sy0) * s->width);
    }
}

static void
NFlush(
    void *uptr)
{
    CPURenderer *c = (CPURenderer *) uptr;
    CPUSurface *s = c->bound;
    int i;

    double t0 = FRAME_DEBUG() ? NowMs() : 0.0;

    if (s != NULL && c->stencil != NULL) {
	for (i = 0; i < c->ncalls; i++) {
	    RunCall(c, s, &c->calls[i]);
	}
    }
    NCancel(uptr);
    if (frameDebug) {
	frameTimes[0] += NowMs() - t0;
    }
}

static void
NDelete(
    void *uptr)
{
    CPURenderer *c = (CPURenderer *) uptr;
    int i;

    for (i = 0; i < c->nimages; i++) {
	ckfree(c->images[i].data);
    }
    if (c->images) {
	ckfree(c->images);
    }
    if (c->calls) {
	ckfree(c->calls);
    }
    if (c->paths) {
	ckfree(c->paths);
    }
    if (c->verts) {
	ckfree(c->verts);
    }
    if (c->frags) {
	ckfree(c->frags);
    }
    if (c->stencil) {
	ckfree(c->stencil);
    }
    if (c->rowMask) {
	ckfree(c->rowMask);
    }
    ckfree(c);
}

/*
 *----------------------------------------------------------------------
 *
 * CPUInit, CPUTerminate --
 *
 *	The device needs only the wl_shm global of the compositor.
 *
 * Results:
 *	CPUInit gives 1 when the compositor has wl_shm, else 0.
 *
 * Side effects:
 *	None.
 *
 *----------------------------------------------------------------------
 */

static int
CPUInit(void)
{
    return tkWl.shm != NULL;
}

static void
CPUTerminate(void)
{
}

/*
 *----------------------------------------------------------------------
 *
 * The output of a window --
 *
 *	A ring of wl_shm buffers of the size of the framebuffer.  A buffer
 *	of another size is made again at the next present.
 *
 *----------------------------------------------------------------------
 */

static void
BufferRelease(
    void *data,
    struct wl_buffer *buffer)
{
    (void) buffer;
    ((CPUBuffer *) data)->busy = 0;
}

static const struct wl_buffer_listener bufferListener = {
    BufferRelease
};

static void
FreeBuffer(
    CPUBuffer *b)
{
    if (b->buffer) {
	wl_buffer_destroy(b->buffer);
    }
    if (b->data) {
	munmap(b->data, b->size);
    }
    memset(b, 0, sizeof(CPUBuffer));
}

static int
OpenShmFile(
    size_t size)
{
    int fd = -1;

#ifdef MFD_CLOEXEC
    fd = memfd_create("tk-wayland-shm", MFD_CLOEXEC | MFD_ALLOW_SEALING);
#endif
    if (fd < 0) {
	char name[] = "/tk-wayland-shm-XXXXXX";
	const char *dir = getenv("XDG_RUNTIME_DIR");
	char path[512];

	snprintf(path, sizeof(path), "%s%s", (dir && *dir) ? dir : "/tmp",
		name);
	fd = mkostemp(path, O_CLOEXEC);
	if (fd < 0) {
	    return -1;
	}
	unlink(path);
    }

    /*
     * posix_fallocate reserves the pages, so that a full tmpfs gives an
     * error here and not a SIGBUS at the first write.  A file system that
     * cannot do it (EINVAL, EOPNOTSUPP) gets ftruncate.
     */
    {
	int err = posix_fallocate(fd, 0, (off_t) size);

	if (err == EINVAL || err == EOPNOTSUPP || err == ENOSYS) {
	    err = (ftruncate(fd, (off_t) size) < 0);
	}
	if (err != 0) {
	    close(fd);
	    return -1;
	}
    }
    return fd;
}

static int
MakeBuffer(
    CPUBuffer *b,
    int width,
    int height)
{
    size_t size;
    struct wl_shm_pool *pool;
    int fd;

    /*
     * The size of a pool and the stride are int32 in the protocol.
     */
    if (width <= 0 || height <= 0 || width > INT32_MAX / 4
	    || (size_t) width * height * 4 > (size_t) INT32_MAX) {
	return 0;
    }
    size = (size_t) width * height * 4;
    fd = OpenShmFile(size);
    if (fd < 0) {
	return 0;
    }
    b->data = (unsigned char *) mmap(NULL, size, PROT_READ | PROT_WRITE,
	    MAP_SHARED, fd, 0);
    if (b->data == MAP_FAILED) {
	b->data = NULL;
	close(fd);
	return 0;
    }
    pool = wl_shm_create_pool(tkWl.shm, fd, (int32_t) size);
    b->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, width * 4,
	    WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    b->size = size;
    b->width = width;
    b->height = height;
    b->busy = 0;
    if (b->buffer == NULL) {
	FreeBuffer(b);
	return 0;
    }
    wl_buffer_add_listener(b->buffer, &bufferListener, b);
    return 1;
}

static int
CPUAttachWindow(
    TkWlWindow *win,
    TkWlWindow *share)
{
    CPUOutput *out;

    (void) share;
    out = (CPUOutput *) ckalloc(sizeof(CPUOutput));
    memset(out, 0, sizeof(CPUOutput));
    out->last = -1;
    win->output = out;
    return 1;
}

static void
CPUDetachWindow(
    TkWlWindow *win)
{
    CPUOutput *out = OUTPUT(win);
    int i;

    if (out == NULL) {
	return;
    }
    for (i = 0; i < CPU_BUFFERS; i++) {
	FreeBuffer(&out->buffers[i]);
    }
    if (out->shadow) {
	ckfree(out->shadow);
    }
    ckfree(out);
    win->output = NULL;
}

static void
CPUResizeWindow(
    TkWlWindow *win,
    int width,
    int height)
{
    (void) win;
    (void) width;
    (void) height;
}

static void
CPUMakeCurrent(
    TkWlWindow *win)
{
    (void) win;
}

static void
CPUSwapWindow(
    TkWlWindow *win)
{
    CPUOutput *out = OUTPUT(win);

    if (out && out->last >= 0 && out->buffers[out->last].buffer) {
	wl_surface_attach(win->surface, out->buffers[out->last].buffer, 0, 0);
	wl_surface_damage_buffer(win->surface, 0, 0, INT32_MAX, INT32_MAX);
	out->buffers[out->last].busy = 1;
    }
    wl_surface_commit(win->surface);
}

/*
 *----------------------------------------------------------------------
 *
 * CPUInitRenderer, CPUFreeRenderer --
 *
 *	Make and free the NanoVG context of a renderer, with the software
 *	back end.
 *
 * Results:
 *	CPUInitRenderer gives 1 on success, else 0.
 *
 * Side effects:
 *	Allocates or frees the NanoVG context and the data of the device.
 *
 *----------------------------------------------------------------------
 */

static int
CPUInitRenderer(
    TkWlRenderer *r,
    int flags)
{
    CPURenderer *c;
    NVGparams params;
    NVGcontext *vg;

    c = (CPURenderer *) ckalloc(sizeof(CPURenderer));
    memset(c, 0, sizeof(CPURenderer));
    c->flags = flags;
    memset(&params, 0, sizeof(params));
    params.userPtr = c;
    params.edgeAntiAlias = (flags & TKWL_ANTIALIAS) ? 1 : 0;
    params.renderCreate = NCreate;
    params.renderCreateTexture = NCreateTexture;
    params.renderDeleteTexture = NDeleteTexture;
    params.renderUpdateTexture = NUpdateTexture;
    params.renderGetTextureSize = NGetTextureSize;
    params.renderViewport = NViewport;
    params.renderCancel = NCancel;
    params.renderFlush = NFlush;
    params.renderFill = NFill;
    params.renderStroke = NStroke;
    params.renderTriangles = NTriangles;
    params.renderDelete = NDelete;

    /* nvgCreateInternal calls renderDelete if it fails. */
    vg = nvgCreateInternal(&params);
    if (vg == NULL) {
	return 0;
    }
    r->data = vg;
    r->deviceData = c;
    return 1;
}

static void
CPUFreeRenderer(
    TkWlRenderer *r)
{
    /* nvgDeleteInternal frees the back end too. */
    if (r->data) {
	nvgDeleteInternal(VG(r));
    }
    r->deviceData = NULL;
}

/*
 *----------------------------------------------------------------------
 *
 * The targets --
 *
 *----------------------------------------------------------------------
 */

static TkWlTarget *
CPUCreateTarget(
    TkWlRenderer *r,
    int width,
    int height)
{
    CPUSurface *s;
    TkWlTarget *t;

    if (width <= 0 || height <= 0) {
	return NULL;
    }
    s = (CPUSurface *) attemptckalloc(sizeof(CPUSurface));
    if (s == NULL) {
	return NULL;
    }
    s->width = width;
    s->height = height;
    s->mask = NULL;
    s->nmask = s->cmask = 0;
    s->ndirty = 0;
    s->pixels = (unsigned char *) attemptckalloc((size_t) width * height * 4);
    if (s->pixels == NULL) {
	ckfree(s);
	return NULL;
    }
    memset(s->pixels, 0, (size_t) width * height * 4);
    t = (TkWlTarget *) ckalloc(sizeof(TkWlTarget));
    t->r = r;
    t->width = width;
    t->height = height;
    t->data = s;
    return t;
}

static void
CPUDeleteTarget(
    TkWlRenderer *r,
    TkWlTarget *t)
{
    CPUSurface *s;

    if (t == NULL) {
	return;
    }
    s = SURF(t);
    if (r && r->deviceData && ((CPURenderer *) r->deviceData)->bound == s) {
	((CPURenderer *) r->deviceData)->bound = NULL;
    }
    if (s) {
	ckfree(s->pixels);
	if (s->mask) {
	    ckfree(s->mask);
	}
	ckfree(s);
    }
    ckfree(t);
}

static int
CPUBindTarget(
    TkWlRenderer *r,
    TkWlTarget *t)
{
    CPURenderer *c = (CPURenderer *) r->deviceData;
    size_t need;

    if (t == NULL) {
	c->bound = NULL;
	return 1;
    }
    c->bound = SURF(t);
    need = (size_t) t->width * t->height;
    if (c->stencilSize < need) {
	if (c->stencil) {
	    ckfree(c->stencil);
	}
	c->stencil = (unsigned char *) attemptckalloc(need);
	if (c->stencil == NULL) {
	    c->stencilSize = 0;
	    c->bound = NULL;
	    return 0;
	}
	c->stencilSize = need;
	memset(c->stencil, 0, need);
    }
    return 1;
}

static void
CPUClearTarget(
    TkWlRenderer *r,
    TkWlTarget *t,
    TkWlColor color)
{
    CPUSurface *s = SURF(t);
    unsigned char px[4];
    size_t i, n = (size_t) s->width * s->height;

    double t0 = FRAME_DEBUG() ? NowMs() : 0.0;

    (void) r;
    px[0] = (unsigned char) (Clamp01(color.r) * 255.0f + 0.5f);
    px[1] = (unsigned char) (Clamp01(color.g) * 255.0f + 0.5f);
    px[2] = (unsigned char) (Clamp01(color.b) * 255.0f + 0.5f);
    px[3] = (unsigned char) (Clamp01(color.a) * 255.0f + 0.5f);
    for (i = 0; i < n; i++) {
	memcpy(s->pixels + i * 4, px, 4);
    }
    AddDirty(s, 0, 0, s->width, s->height);
    if (frameDebug) {
	frameTimes[2] += NowMs() - t0;
    }
}

/*
 * Clip a rectangle of size w x h at (*sx, *sy) in a surface of size
 * sw x sh, and move (*dx, *dy) with it.
 */

static void
ClipRect(
    int sw, int sh,
    int *sx, int *sy,
    int *w, int *h,
    int *dx, int *dy)
{
    if (*sx < 0) {
	*w += *sx;
	*dx -= *sx;
	*sx = 0;
    }
    if (*sy < 0) {
	*h += *sy;
	*dy -= *sy;
	*sy = 0;
    }
    if (*sx + *w > sw) {
	*w = sw - *sx;
    }
    if (*sy + *h > sh) {
	*h = sh - *sy;
    }
}

static void
CPUCopyTarget(
    TkWlRenderer *r,
    TkWlTarget *src,
    int sx, int sy,
    int w, int h,
    TkWlTarget *dst,
    int dx, int dy)
{
    CPUSurface *s = SURF(src), *d = SURF(dst);
    int j;

    (void) r;
    ClipRect(s->width, s->height, &sx, &sy, &w, &h, &dx, &dy);
    ClipRect(d->width, d->height, &dx, &dy, &w, &h, &sx, &sy);
    if (w <= 0 || h <= 0) {
	return;
    }
    AddDirty(d, dx, dy, dx + w, dy + h);

    /* Rows can overlap in a scroll: go against the move. */
    if (s == d && dy > sy) {
	for (j = h - 1; j >= 0; j--) {
	    memmove(d->pixels + ((size_t) (dy + j) * d->width + dx) * 4,
		    s->pixels + ((size_t) (sy + j) * s->width + sx) * 4,
		    (size_t) w * 4);
	}
    } else {
	for (j = 0; j < h; j++) {
	    memmove(d->pixels + ((size_t) (dy + j) * d->width + dx) * 4,
		    s->pixels + ((size_t) (sy + j) * s->width + sx) * 4,
		    (size_t) w * 4);
	}
    }
}

static int
CPUReadTarget(
    TkWlRenderer *r,
    TkWlTarget *t,
    int x, int y,
    int w, int h,
    unsigned char *rgba)
{
    CPUSurface *s = SURF(t);
    int dx = 0, dy = 0, cw = w, ch = h, j;

    (void) r;
    if (w <= 0 || h <= 0 || s == NULL) {
	return 0;
    }
    memset(rgba, 0, (size_t) w * h * 4);
    ClipRect(s->width, s->height, &x, &y, &cw, &ch, &dx, &dy);
    if (cw <= 0 || ch <= 0) {
	return 1;
    }
    for (j = 0; j < ch; j++) {
	memcpy(rgba + ((size_t) (dy + j) * w + dx) * 4,
		s->pixels + ((size_t) (y + j) * s->width + x) * 4,
		(size_t) cw * 4);
    }
    return 1;
}

static int
CPUImageFromTarget(
    TkWlRenderer *r,
    TkWlTarget *src,
    int x, int y,
    int w, int h)
{
    unsigned char *rgba;
    int image;

    if (w <= 0 || h <= 0 || SURF(src) == NULL) {
	return 0;
    }
    rgba = (unsigned char *) attemptckalloc((size_t) w * h * 4);
    if (rgba == NULL) {
	return 0;
    }
    CPUReadTarget(r, src, x, y, w, h, rgba);
    image = nvgCreateImageRGBA(VG(r), w, h,
	    NVG_IMAGE_NEAREST | NVG_IMAGE_PREMULTIPLIED, rgba);
    ckfree(rgba);
    return image > 0 ? image : 0;
}

/*
 *----------------------------------------------------------------------
 *
 * CPUClipMask --
 *
 *	Set the clip mask of a target: 1 for each pixel whose center is
 *	inside a rectangle, else 0.  The mask stays until the next call.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Replaces the clip rectangles of the target.
 *
 *----------------------------------------------------------------------
 */

static void
CPUClipMask(
    TkWlRenderer *r,
    TkWlTarget *t,
    const TkWlRect *rects,
    int count)
{
    CPUSurface *s = SURF(t);
    int i;
    double t0 = FRAME_DEBUG() ? NowMs() : 0.0;

    /*
     * Keep the rectangles, not a byte for each pixel: a window with many
     * children sets its mask at each draw of each widget.
     */

    (void) r;
    s->nmask = 0;
    if (count > s->cmask) {
	s->mask = (int (*)[4]) ckrealloc(s->mask, sizeof(int[4]) * count);
	s->cmask = count;
    }
    for (i = 0; i < count; i++) {
	int x0 = (int) ceilf(rects[i].x - 0.5f);
	int x1 = (int) ceilf(rects[i].x + rects[i].w - 0.5f);
	int y0 = (int) ceilf(rects[i].y - 0.5f);
	int y1 = (int) ceilf(rects[i].y + rects[i].h - 0.5f);

	if (x0 < 0) {
	    x0 = 0;
	}
	if (y0 < 0) {
	    y0 = 0;
	}
	if (x1 > s->width) {
	    x1 = s->width;
	}
	if (y1 > s->height) {
	    y1 = s->height;
	}
	if (x1 > x0 && y1 > y0) {
	    s->mask[s->nmask][0] = x0;
	    s->mask[s->nmask][1] = y0;
	    s->mask[s->nmask][2] = x1;
	    s->mask[s->nmask][3] = y1;
	    s->nmask++;
	}
    }
    if (frameDebug) {
	frameTimes[1] += NowMs() - t0;
    }
}

/*
 *----------------------------------------------------------------------
 *
 * ShadowCheck --
 *
 *	With TK_WAYLAND_DEBUG_SHADOW: model a compositor that keeps its own
 *	copy of the window and copies only the damaged rectangles of each
 *	new buffer into it (as weston and Hyprland do with wl_shm).  After
 *	each present, compare that copy with the target, and write one
 *	line to stderr: "tkWaylandShadow: frame N WxH bad B", with B the
 *	number of pixels that differ.  B must be 0: else the screen shows
 *	stale parts of older frames.
 *
 * Results:
 *	None.
 *
 * Side effects:
 *	Updates the copy of the window, and writes one line to stderr.
 *
 *----------------------------------------------------------------------
 */

static void
ShadowCheck(
    CPUOutput *out,
    const CPUBuffer *b,
    CPUSurface *s,
    int fbW, int fbH,
    const int (*rects)[4],
    int count)
{
    int i, x, y, bad = 0, stale = 0;
    int w = fbW < s->width ? fbW : s->width;
    int h = fbH < s->height ? fbH : s->height;

    if (out->shadow == NULL || out->shadowW != fbW || out->shadowH != fbH) {
	if (out->shadow) {
	    ckfree(out->shadow);
	}
	out->shadow = (unsigned char *) attemptckalloc((size_t) fbW * fbH * 4);
	if (out->shadow == NULL) {
	    out->shadowW = out->shadowH = 0;
	    return;
	}
	memset(out->shadow, 0, (size_t) fbW * fbH * 4);
	out->shadowW = fbW;
	out->shadowH = fbH;
    }
    for (i = 0; i < count; i++) {
	for (y = rects[i][1]; y < rects[i][3] && y < h; y++) {
	    for (x = rects[i][0]; x < rects[i][2] && x < w; x++) {
		const unsigned char *bp = b->data + ((size_t) y * fbW + x) * 4;
		unsigned char *dp = out->shadow + ((size_t) y * fbW + x) * 4;

		dp[0] = bp[2];
		dp[1] = bp[1];
		dp[2] = bp[0];
		dp[3] = bp[3];
	    }
	}
    }
    for (y = 0; y < h; y++) {
	if (memcmp(out->shadow + (size_t) y * fbW * 4,
		s->pixels + (size_t) y * s->width * 4, (size_t) w * 4) != 0) {
	    for (x = 0; x < w; x++) {
		if (memcmp(out->shadow + ((size_t) y * fbW + x) * 4,
			s->pixels + ((size_t) y * s->width + x) * 4, 4)) {
		    bad++;
		}
	    }
	}
    }
    for (y = 0; y < h; y++) {
	for (x = 0; x < w; x++) {
	    const unsigned char *bp = b->data + ((size_t) y * fbW + x) * 4;
	    const unsigned char *sp = s->pixels + ((size_t) y * s->width + x) * 4;

	    if (bp[0] != sp[2] || bp[1] != sp[1] || bp[2] != sp[0]
		    || bp[3] != sp[3]) {
		stale++;
	    }
	}
    }
    fprintf(stderr, "tkWaylandShadow: frame %d %dx%d bad %d stale %d\n",
	    ++out->frames, fbW, fbH, bad, stale);
}

/*
 *----------------------------------------------------------------------
 *
 * CPUPresent --
 *
 *	Put a target on the screen: copy it into a free wl_shm buffer of
 *	the window, ask for a frame callback, and commit the buffer with
 *	the damage.  The buffer gets the full target.  The damage is the
 *	damage of Tk plus each rectangle of the target that changed since
 *	the last present (AddDirty): a compositor may copy only the damage
 *	of a wl_shm buffer.
 *
 *	With TK_WAYLAND_DEBUG_DAMAGE, each present writes the line of the
 *	GL device (origin of the rectangles at the bottom left), so that
 *	waylandDamage.test reads both devices.
 *
 * Results:
 *	1 if the target was presented, else 0.
 *
 * Side effects:
 *	Commits a wl_shm buffer to the surface of the window, and clears the
 *	changed rectangles of the target.
 *
 *----------------------------------------------------------------------
 */

/*
 * Copy a rectangle of the target into a buffer: RGBA bytes to ARGB8888
 * pixels (B, G, R, A bytes in memory).  The part of the buffer outside
 * the target is 0.
 */

static void
FillBuffer(
    CPUBuffer *b,
    const CPUSurface *s,
    int x0,
    int y0,
    int x1,
    int y1)
{
    int x, y, xe, w = b->width;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > b->width) x1 = b->width;
    if (y1 > b->height) y1 = b->height;
    xe = x1 < s->width ? x1 : s->width;
    for (y = y0; y < y1; y++) {
	uint32_t *dp = (uint32_t *) (b->data + ((size_t) y * w + x0) * 4);

	x = x0;
	if (y < s->height) {
	    const uint32_t *sp = (const uint32_t *) (s->pixels
		    + ((size_t) y * s->width + x0) * 4);

	    /* Swap the bytes 0 and 2 of each pixel. */
	    for (; x < xe; x++) {
		uint32_t p = *sp++;

		*dp++ = (p & 0xff00ff00u) | ((p & 0xffu) << 16)
			| ((p >> 16) & 0xffu);
	    }
	}
	for (; x < x1; x++) {
	    *dp++ = 0;
	}
    }
}

static int
CPUPresent(
    TkWlRenderer *r,
    TkWlWindow *win,
    TkWlTarget *t,
    const TkWlRect *damage,
    int count)
{
    static int checked = 0, debug = 0, shadow = 0;
    CPUOutput *out = OUTPUT(win);
    CPUSurface *s = SURF(t);
    CPUBuffer *b = NULL;
    int rects[TKWL_MAX_DAMAGE + CPU_DIRTY][4];
    int n = 0, full, fbW = 0, fbH = 0, i, j;
    double t0;

    (void) r;
    if (out == NULL || s == NULL || win->surface == NULL) {
	return 0;
    }
    if (!checked) {
	checked = 1;
	debug = (getenv("TK_WAYLAND_DEBUG_DAMAGE") != NULL);
	shadow = (getenv("TK_WAYLAND_DEBUG_SHADOW") != NULL);
    }
    TkWlGetFramebufferSize(win, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0) {
	return 0;
    }

    t0 = FRAME_DEBUG() ? NowMs() : 0.0;

    /* A free buffer that exists, the oldest first, else a new one. */
    for (i = 0; i < CPU_BUFFERS; i++) {
	CPUBuffer *c = &out->buffers[(out->last + 1 + i + CPU_BUFFERS)
		% CPU_BUFFERS];

	if (c->buffer && !c->busy) {
	    b = c;
	    break;
	}
    }
    for (i = 0; b == NULL && i < CPU_BUFFERS; i++) {
	if (out->buffers[i].buffer == NULL) {
	    b = &out->buffers[i];
	}
    }
    if (b == NULL) {
	return 0;
    }
    if (b->buffer == NULL || b->width != fbW || b->height != fbH) {
	FreeBuffer(b);
	if (!MakeBuffer(b, fbW, fbH)) {
	    return 0;
	}
	b->stale = 1;
    }

    /*
     * The damage: the rectangles of Tk and the changed rectangles of the
     * target.  A buffer of a new size, or no damage, damages all.
     */
    full = (count <= 0) || out->last < 0
	    || out->buffers[out->last].width != fbW
	    || out->buffers[out->last].height != fbH;
    if (!full) {
	if (count > TKWL_MAX_DAMAGE) {
	    count = TKWL_MAX_DAMAGE;
	}
	for (i = 0; i < count; i++) {
	    rects[n][0] = (int) damage[i].x;
	    rects[n][1] = (int) damage[i].y;
	    rects[n][2] = (int) (damage[i].x + damage[i].w);
	    rects[n][3] = (int) (damage[i].y + damage[i].h);
	    n++;
	}
	for (i = 0; i < s->ndirty; i++) {
	    for (j = 0; j < 4; j++) {
		rects[n][j] = s->dirty[i][j];
	    }
	    n++;
	}
    } else {
	rects[0][0] = rects[0][1] = 0;
	rects[0][2] = fbW;
	rects[0][3] = fbH;
	n = 1;
    }
    s->ndirty = 0;
    /*
     * Fill the buffer: the parts of the target that changed since its
     * last use, and the damage of this frame.  Then each other buffer
     * notes the damage of this frame as stale.
     */

    {
	double area = 0.0;

	for (i = 0; i < b->nstale; i++) {
	    area += (double) (b->staleRects[i][2] - b->staleRects[i][0])
		    * (b->staleRects[i][3] - b->staleRects[i][1]);
	}
	for (i = 0; i < n; i++) {
	    area += (double) (rects[i][2] - rects[i][0])
		    * (rects[i][3] - rects[i][1]);
	}
	if (area * 2.0 > (double) fbW * fbH) {
	    b->stale = 1;
	}
    }
    if (b->stale || full) {
	FillBuffer(b, s, 0, 0, fbW, fbH);
    } else {
	for (i = 0; i < b->nstale; i++) {
	    FillBuffer(b, s, b->staleRects[i][0], b->staleRects[i][1],
		    b->staleRects[i][2], b->staleRects[i][3]);
	}
	for (i = 0; i < n; i++) {
	    FillBuffer(b, s, rects[i][0], rects[i][1], rects[i][2],
		    rects[i][3]);
	}
    }
    b->stale = 0;
    b->nstale = 0;
    for (j = 0; j < CPU_BUFFERS; j++) {
	CPUBuffer *o = &out->buffers[j];

	if (o == b || o->buffer == NULL || o->stale) {
	    continue;
	}
	if (full || o->nstale + n > CPU_STALE) {
	    o->stale = 1;
	    continue;
	}
	for (i = 0; i < n; i++) {
	    memcpy(o->staleRects[o->nstale++], rects[i], sizeof(rects[i]));
	}
    }

    if (debug) {
	/* One line, before the requests that WAYLAND_DEBUG prints. */
	if (full) {
	    fprintf(stderr, "tkWaylandDamage: %dx%d full nodamage\n", fbW, fbH);
	} else {
	    fprintf(stderr, "tkWaylandDamage: %dx%d", fbW, fbH);
	    for (i = 0; i < n; i++) {
		fprintf(stderr, " %d,%d,%d,%d", rects[i][0], fbH - rects[i][3],
			rects[i][2] - rects[i][0], rects[i][3] - rects[i][1]);
	    }
	    fprintf(stderr, "\n");
	}
    }
    TkWlApplyBufferScale(win);
    wl_surface_attach(win->surface, b->buffer, 0, 0);
    for (i = 0; i < n; i++) {
	if (rects[i][2] > rects[i][0] && rects[i][3] > rects[i][1]) {
	    wl_surface_damage_buffer(win->surface, rects[i][0], rects[i][1],
		    rects[i][2] - rects[i][0], rects[i][3] - rects[i][1]);
	}
    }
    if (shadow) {
	ShadowCheck(out, b, s, fbW, fbH, (const int (*)[4]) rects, n);
    }
    b->busy = 1;
    out->last = (int) (b - out->buffers);
    TkWlRequestFrame(win);
    wl_surface_commit(win->surface);
    TkWlNoteCommit(win);
    if (frameDebug) {
	fprintf(stderr, "tkWaylandFrame: %dx%d draw %.1f mask %.1f clear %.1f"
		" present %.1f ms, %s damage\n", fbW, fbH, frameTimes[0],
		frameTimes[1], frameTimes[2], NowMs() - t0,
		full ? "full" : "partial");
	frameTimes[0] = frameTimes[1] = frameTimes[2] = 0.0;
    }
    return 1;
}

const TkWlDevice tkWlCPUDevice = {
    .name = "cpu",
    .init = CPUInit,
    .terminate = CPUTerminate,
    .attachWindow = CPUAttachWindow,
    .detachWindow = CPUDetachWindow,
    .resizeWindow = CPUResizeWindow,
    .makeCurrent = CPUMakeCurrent,
    .swapWindow = CPUSwapWindow,
    .initRenderer = CPUInitRenderer,
    .freeRenderer = CPUFreeRenderer,
    .createTarget = CPUCreateTarget,
    .deleteTarget = CPUDeleteTarget,
    .bindTarget = CPUBindTarget,
    .clearTarget = CPUClearTarget,
    .copyTarget = CPUCopyTarget,
    .readTarget = CPUReadTarget,
    .imageFromTarget = CPUImageFromTarget,
    .clipMask = CPUClipMask,
    .present = CPUPresent
};

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
