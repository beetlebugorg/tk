/*
 * tkWaylandInt.h --
 *
 *	This file contains declarations that are shared among the
 *	Wayland-specific parts of Tk.
 *
 * Copyright © 1995-1997 Sun Microsystems, Inc.
 * Copyright © 2026 Kevin Walzer
 * Copyright © 2026 Marc Culler
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#ifndef _TkWaylandINT_H
#define _TkWaylandINT_H

#include "tkInt.h"
#include "tkUnixInt.h"
#include "tkFont.h"
#include <xkbcommon/xkbcommon.h>
#include "tkWaylandDisplay.h"
#include "tkIntPlatDecls.h"
#include "tkWaylandDefault.h"
#include "tkWaylandDebug.h"

#include <fontconfig/fontconfig.h>
#include <hb.h>
#include <SheenBidi/SheenBidi.h>

#include <systemd/sd-bus.h>

#ifdef SD_BUS_ERROR_NULL
extern sd_bus *ibus_bus;
#endif

/*
 * The renderer interface.  Only the renderer files include NanoVG and the
 * headers of OpenGL ES and EGL.
 */
#include "tkWaylandRender.h"
#include <sys/stat.h>

/*
 * Opaque forward declaration for the Wayland subsurface popup primitive
 * (implemented in tkWaylandPopup.c).
 */
typedef struct TkWaylandPopup TkWaylandPopup;
extern int shutdownInProgress;

/*
 * Global Wayland objects - defined in tkWaylandInit.c and shared with other modules.
 */
extern struct wl_display *waylandDisplay;
extern struct wl_compositor *waylandCompositor;
extern struct wl_subcompositor *waylandSubcompositor;
extern struct wl_shm *waylandShm;
extern struct xdg_wm_base *waylandWmBase;
extern struct wl_seat *waylandSeat;

/*
 *----------------------------------------------------------------------
 *
 * Font System Structures (from tkWaylandFont.c)
 *
 *	Shared font structures for HarfBuzz shaping, Fontconfig fallback,
 *	and NanoVG rendering.
 *
 *----------------------------------------------------------------------
 */

/* Tuning constants for font shaping */
#define MAX_FACES           64      /* Max fallback faces per logical font.  */
#define MAX_GLYPHS          5120    /* Max glyphs per shaped buffer.         */
#define MAX_BIDI_RUNS       32      /* Max bidi level runs.                  */
#define MAX_CLUSTER_BREAKS  512     /* Max cluster break positions.          */
#define MAX_STRING_CACHE    1024    /* Max bytes stored in one cache slot.   */
#define CACHE_SLOTS         8       /* Number of LRU shaper cache entries.   */

/*
 * BidiRun
 *
 *   One bidirectional level run produced by SheenBidi.  Offsets are in
 *   UCS-4 character indices (not bytes); the shaper converts to bytes.
 */
typedef struct {
    int offset;     /* Character index of run start in the decoded array. */
    int len;        /* Length in characters.                              */
    int isRTL;      /* 1 = right-to-left, 0 = left-to-right.             */
} BidiRun;

/*
 * WaylandFtFace
 *
 *   One font face from Fontconfig, with lazily-loaded HarfBuzz state and
 *   the NanoVG font id for this face.
 */
typedef struct WaylandFtFace {
    FcPattern  *source;         /* FC pattern — owned by fontset, not us.   */
    FcCharSet  *charset;        /* Character coverage — owned by us.        */

    /* HarfBuzz state (loaded lazily on first shape call). */
    hb_font_t  *hbFont;
    hb_blob_t  *hbBlob;
    hb_face_t  *hbFace;
    int         isLoaded;       /* Non-zero once hbFont is ready.           */

    /* NanoVG handle for this face (loaded lazily on first draw). */
    char        nvgName[64];    /* Unique name used with nvgCreateFont.     */
    int         nvgFontId;      /* -1 until loaded.                         */
    char       *filePath;       /* Font file path (strdup'd).               */
    int         faceIndex;      /* Index within font file (for TTC etc.).   */

    /* Metrics (filled when hbFont is loaded). */
    double      unitsPerEm;
    double      ascender;
    double      descender;
} WaylandFtFace;

/*
 * Per-renderer font registration.
 * NanoVG font IDs are local to the NanoVG context of a renderer.
 */
typedef struct NvgFontContext {
    TkWlRenderer *vg;
    int fontId;
    struct NvgFontContext *next;
} NvgFontContext;


/*
 * ShapedGlyphBuffer
 *
 *   Output of WaylandShaper_ShapeString.  Contains per-glyph advance and
 *   cluster information for measuring and rendering.
 */
typedef struct ShapedGlyphBuffer {
    struct {
        int          faceIndex;   /* Which WaylandFtFace produced this glyph. */
        unsigned int glyphId;     /* HarfBuzz glyph id.                       */
        int          x;           /* Visual X offset from string origin (px).  */
        int          y;           /* Vertical offset (pixels, usually 0).      */
        int          advanceX;    /* Width in pixels.                          */
        int          byteOffset;  /* Byte offset in source UTF-8 string.       */
        int          clusterLen;  /* Bytes in this cluster.                    */
        int          isRTL;       /* 1 if from an RTL run.                     */

        /* UTF-8 for this cluster (for nvgText rendering). */
        char         clusterUtf8[16];
        int          clusterUtf8Len;
    } glyphs[MAX_GLYPHS];
    int glyphCount;

    /* Visual index: sorted by screen X for cursor placement. */
    struct {
        int x;
        int advanceX;
        int byteStart;
        int byteEnd;
        int isRTL;
    } visualIndex[MAX_GLYPHS];
    int indexCount;

    int totalAdvance;            /* Total pixel width of the shaped string.   */

    /* Cluster break byte offsets for line fitting. */
    int clusterBreaks[MAX_CLUSTER_BREAKS];
    int clusterBreakCount;
} ShapedGlyphBuffer;

/*
 * WaylandShaper
 *
 *   Persistent per-font shaping state.
 */
typedef struct WaylandShaper {
    hb_buffer_t *buffer;        /* Reused HarfBuzz buffer.                  */

    /* Direct-mapped character → face cache (64 slots). */
    struct {
        FcChar32 uc;
        int      faceIdx;
    } charCache[64];

    /* Multi-entry string result cache (round-robin). */
    struct {
        char              text[MAX_STRING_CACHE];
        int               len;
        ShapedGlyphBuffer buffer;
        int               valid;
    } cache[CACHE_SLOTS];
    int cacheNext;

    int shapeErrors;
} WaylandShaper;

/*
 * WaylandFont
 *
 *   Main platform font structure.  TkFont MUST be first.
 */
typedef struct WaylandFont {
    TkFont          font;           /* Generic Tk font data — MUST be first. */

    /* Fontconfig multi-face array. */
    WaylandFtFace  *faces;
    int             nfaces;
    FcFontSet      *fontset;        /* Owned; destroyed in DeleteFont.       */
    FcPattern      *pattern;        /* Request pattern (owned).              */

    /* Convenience: nvgFontId of faces[0], set by EnsureNvgFont. */
    int             nvgFontId;

    /* Metrics (from the primary face via stbtt). */
    int             pixelSize;
    int             underlinePos;
    int             barHeight;

    /* Shaper. */
    WaylandShaper   shaper;

    /* Fonts are stored per context. */
    NvgFontContext *nvgContexts;
    int             nvgContextCount;

    /*
     * Bumped every time InitFont() (re)initializes this WaylandFont in
     * place (e.g. on "font configure" of a named font). Folded into
     * each face's nvgName so a reconfigured font can never collide
     * with the NanoVG font entry registered under its old content --
     * nvgFindFont()/fontstash has no font-removal API, so an unchanged
     * name would keep resolving to the stale glyph data forever.
     */
    unsigned int    generation;
} WaylandFont;

MODULE_SCOPE int TkWaylandClusterBoundaryAtOrBefore(Tk_Font tkfont,
	   const char *source, Tcl_Size numBytes, int bytePos);

/*
 *----------------------------------------------------------------------
 *
 * WmAttributes – per-window wm attribute state.
 *
 *----------------------------------------------------------------------
 */

typedef struct {
    double alpha;       /* 0.0 = transparent, 1.0 = opaque */
    int    topmost;
    int    zoomed;
    int    fullscreen;
} WmAttributes;

typedef enum {
    WMATT_ALPHA,
    WMATT_FULLSCREEN,
    WMATT_TOPMOST,
    WMATT_TYPE,
    WMATT_ZOOMED,
    _WMATT_LAST_ATTRIBUTE
} WmAttribute;

extern const char *const WmAttributeNames[];

/*
 * Each TkWlWindow has its WindowUserPointer set to the address of one of the
 * following structs.  This allows finding the TkWindow which wraps a given
 * Wayland window, as well as accessing other Tk specific data about the window.
 * The structs are also stored in a linked list so the setupProc or checkProc
 * can iterate through all Wayland windows in the application.
 */

/* Flag values */
#define TKWL_NEEDS_DISPLAY       1
#define TKWL_DONT_SWAP           2
#define TKWL_NEVER_FOCUSED       4
#define TKWL_IS_DRAWING          8
#define TKWL_SHOWN               16	/* The window has been shown. */
#define TKWL_EARLY_EXPOSE_QUEUED (1 << 30)

#define TKWL_MAX_DAMAGE 8	/* Rectangles in the damage of one present. */

typedef struct TkWlInfo {
    TkWlWindow *wlWindow;
    TkWindow *winPtr;
    TkWlRenderer *r;		/* The renderer of the window. */
    unsigned int flags;
    int damageCount;		/* Number of rectangles in damage. */
    XRectangle damage[TKWL_MAX_DAMAGE];
				/* Parts of the backing store that changed
				 * since the last swap, in window
				 * coordinates. */
    int presentWidth;		/* Framebuffer size at the last swap. */
    int presentHeight;
    struct TkWlInfo *nextPtr;
} TkWlInfo;

/*
 *----------------------------------------------------------------------
 *
 * Drawing Context Structure
 *
 *	Temporary structure used during drawing operations to maintain
 *	state and ensure proper cleanup.
 *
 *----------------------------------------------------------------------
 */

typedef struct {
    TkWlRenderer *r;         /* The renderer of this draw. */
    Drawable    drawable;    /* Target drawable */
    TkWlWindow *wlWindow;  /* Associated Wayland window */
    int         width;       /* Drawable width */
    int         height;      /* Drawable height */
    int         offsetX;     /* Offset of child widget */
    int         offsetY;     /* Offset of child widget */
    int         nestedFrame; /* Frame within frame */
    int         isPixmap;   /* Set to 1 if drawing to an off-screen FBO, 0 for Window */
    TkWlTarget *target;     /* The target of the draw. */
    void		*winPtr;    /* TkWindow pointer. */
    float	scale;      /* Scale of the frame; 0 for a pixmap. */
    float	originX;    /* Origin of the widget in the toplevel, */
    float	originY;    /* in logical pixels. */
} TkWaylandDrawingContext;

/*
 *----------------------------------------------------------------------
 *
 * Minimal Graphics Context Structure
 *
 *	Internal GC used by all drawing operations.
 *
 *----------------------------------------------------------------------
 */

typedef struct TkWaylandGC {
    unsigned long foreground; /* Foreground color (pixel value) */
    unsigned long background; /* Background color (pixel value) */
    int           line_width; /* Line width in pixels */
    int           line_style; /* LineSolid, LineOnOffDash, etc. */
    int           cap_style;  /* CapButt, CapRound, CapProjecting */
    int           join_style; /* JoinMiter, JoinRound, JoinBevel */
    int           fill_rule;  /* EvenOddRule or WindingRule */
    int           arc_mode;   /* ArcChord or ArcPieSlice */
    void         *font;       /* Font handle (reserved) */
    int           fill_style; /* FillSolid, FillStippled, FillOpaqueStippled */
    Pixmap        stipple;    /* 1-bit stipple pixmap, or None */
    int           ts_x_origin;/* Stipple origin, drawable coordinates */
    int           ts_y_origin;
    unsigned char *dash_list; /* Dash lengths (Tcl_Alloc'd), or NULL for the
                               * X11 default of {4, 4} */
    int           dash_count; /* Entries in dash_list */
    int           dash_offset;/* Starting phase into the dash pattern */
} TkWaylandGC;

/*
 *----------------------------------------------------------------------
 *
 * Pixmap Structure
 *
 *	A Pixmap is a wrapper for a target of a renderer, with optional
 *	storage for 1‑bit bitmap data used by XCopyPlane.
 *
 *----------------------------------------------------------------------
 */

typedef struct TkWaylandPixmap {
    TkWlTarget *target;             /* The pixels of the pixmap. */
    TkWlWindow *wlWindow;         /* Window whose renderer owns the target */
    int width;                      /* Pixmap width in pixels */
    int height;                     /* Pixmap height in pixels */
    int depth;                      /* Pixel depth (1 for bitmaps, 24/32 for colour) */
    int isBitmap;                   /* 1 if this is a 1‑bit bitmap pixmap */
    unsigned char *bitmapData;      /* Stored bitmap bits (only for isBitmap) */
    int bitmapBytesPerLine;         /* Bytes per row in bitmapData */
    int stippleImage;               /* Cached stipple mask image id
                                     * (0 = none); see TkWaylandGetStippleImage */
    TkWlRenderer *stippleVg;        /* The renderer that owns stippleImage */
} TkWaylandPixmap;

/*
 *----------------------------------------------------------------------
 *
 * Pixmap Helper Functions
 *
 *----------------------------------------------------------------------
 */

TkWaylandPixmap* TkWaylandPixmapFromPixmap(Pixmap pixmap);

/* Store bitmap data in a pixmap (called from XCreateBitmapFromData). */
MODULE_SCOPE void TkWaylandSetBitmapData(
    Pixmap pixmap,
    const char *data,
    int width,
    int height);

/* Stippling (X11 FillStippled / FillOpaqueStippled) support. */
MODULE_SCOPE int   TkWaylandGetStippleImage(TkWlRenderer *r,
                       TkWaylandPixmap *pixmapPtr);
MODULE_SCOPE void  TkWaylandFreeStippleImage(TkWaylandPixmap *pixmapPtr);
MODULE_SCOPE float TkWaylandStippleDensity(GC gc);

/*
 *----------------------------------------------------------------------
 *
 * The TkWindow structure contains a pointer to a struct TkWindowPrivate for
 * storing information specific to a port of Tk.  We use it for the Wayland client and
 * the backing store of the window and for storing a string
 * for TkpGetString.
 *
 *----------------------------------------------------------------------
 */

typedef struct {
    float x, y, w, h;
} clipRect;

/*
 * Flags for TkWindowPrivate.flags. Note this is a distinct namespace
 * from the TKWL_* flags above, which belong to TkWlInfo (per-toplevel
 * state), not TkWindowPrivate (per-window state).
 */

typedef struct TkWindowPrivate {
    TkWlWindow *wlWindow;
    TkWlTarget *target;		/* The backing store of a toplevel. */
    Tcl_DString pendingText;
    /* Support for subwindow clipping. */
    clipRect *clipRectBuffer;
    int clipRectBufferSize;
    int clipRectCount;
    TkWlRect *maskRects;	/* The clip mask: the clip rectangles and */
    int maskRectCount;		/* the parts outside the bounds. */
    int flags;
    int clipDirty;
    Window container;		/* ID of the window whose clipping rectangles
				 * include this one, or None.  Not a pointer,
				 * which would dangle once that window is
				 * destroyed: see TkWaylandGetContainer. */
    clipRect containerRect;
    clipRect boundsRect;
} TkWlWindowData;

/*
 *----------------------------------------------------------------------
 *
 * GC value-mask constants (mirror X11 values for compatibility)
 *
 *----------------------------------------------------------------------
 */

#ifndef GCForeground
#define GCForeground    (1L<<2)
#endif
#ifndef GCBackground
#define GCBackground    (1L<<3)
#endif
#ifndef GCLineWidth
#define GCLineWidth     (1L<<4)
#endif
#ifndef GCLineStyle
#define GCLineStyle     (1L<<5)
#endif
#ifndef GCCapStyle
#define GCCapStyle      (1L<<6)
#endif
#ifndef GCJoinStyle
#define GCJoinStyle     (1L<<7)
#endif
#ifndef GCFillRule
#define GCFillRule      (1L<<9)
#endif
#ifndef GCArcMode
#define GCArcMode       (1L<<22)
#endif
#ifndef GCFont
#define GCFont          (1L<<14)
#endif

/*
 *----------------------------------------------------------------------
 *
 * Decoration constants
 *
 *----------------------------------------------------------------------
 */

#define TITLE_BAR_HEIGHT    30
#define BORDER_WIDTH        1
#define BUTTON_WIDTH        30
#define BUTTON_HEIGHT       30
#define BUTTON_SPACING      5
#define CORNER_RADIUS       6.0f
#define SHADOW_BLUR         20.0f

#define RESIZE_NONE     0
#define RESIZE_LEFT     (1 << 0)
#define RESIZE_RIGHT    (1 << 2)
#define RESIZE_TOP      (1 << 1)
#define RESIZE_BOTTOM   (1 << 3)

/*
 *----------------------------------------------------------------------
 *
 * Windows, Pixmaps, and Drawables
 *
 *----------------------------------------------------------------------
 */

Drawable TkWaylandDrawableForTkWindow(TkWindow *winPtr);
TkWindow* TkWaylandTkWindowFromDrawable(Drawable drawable);
Drawable TkWaylandDrawableForPixmap(TkWaylandPixmap *pixmap);
TkWaylandPixmap* TkWaylandPixmapFromDrawable(Drawable drawable);
bool TkWaylandDrawableIsPixmap(Drawable drawable);
Tk_Window GetToplevelOfWidget(Tk_Window tkwin);

/*
 *----------------------------------------------------------------------
 *
 * Wayland Initialization and Cleanup
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int  TkWaylandInitialize(Tcl_Interp *interp);
MODULE_SCOPE void TkWaylandShutdown(void *clientData);
MODULE_SCOPE void TkWaylandClipboardCleanup(void);
MODULE_SCOPE int TkWaylandClipboardEarlyInit(void);

/*
 *----------------------------------------------------------------------
 *
 * Wayland app_id support
 *
 *	app_id tracks [tk appname] by pulling from Tk's own state at
 *	toplevel-creation time - see TkWaylandSyncAppId (static,
 *	tkWaylandInit.c only). No generic Tk code needs to change for
 *	this to work. The compositor resolves the icon itself from
 *	app_id against the matching installed .desktop file - Tk does
 *	not need to look up or load that icon itself.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void        TkWaylandSetAppId(const char *appId);
MODULE_SCOPE const char *TkWaylandGetAppId(void);

/*
 *----------------------------------------------------------------------
 *
 * Window Management
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWlWindow *TkWaylandGetWlWindow(TkWindow *winPtr);
MODULE_SCOPE int	TkWaylandGetScreenSize(int *xPtr, int *yPtr,
			    int *widthPtr, int *heightPtr,
			    int *mmWidthPtr, int *mmHeightPtr);

MODULE_SCOPE TkWlWindow *TkWaylandCreateWindow(
    TkWindow   *tkWin,
    int         width,
    int         height,
    const char *title,
    Drawable   *drawableOut);


MODULE_SCOPE void        TkWaylandDestroyWindow(TkWlWindow *wlWindow);
MODULE_SCOPE void        TkWaylandCursorPointerWindow(TkWlWindow *wlWindow);
MODULE_SCOPE void        TkWaylandCursorForgetWindow(TkWlWindow *wlWindow);
MODULE_SCOPE Drawable    TkWaylandGetDrawable(TkWlWindow *w);
MODULE_SCOPE TkWindow*   TkWaylandGetTkWindow(TkWlWindow *wlWindow);
MODULE_SCOPE TkWlWindow* TkWaylandGetWlWindowFromDrawable(Drawable drawable);
MODULE_SCOPE void        TkWaylandUpdateWindowSize(TkWlWindow *wlWindow,
						int width, int height);
MODULE_SCOPE void        TkWaylandResizeWindow(TkWlWindow *w,
					    int width, int height);


/*
 *----------------------------------------------------------------------
 *
 * Drawing Context Management
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int         TkWaylandBeginDraw(Drawable drawable, GC gc, TkWaylandDrawingContext *dcPtr);
MODULE_SCOPE void        TkWaylandEndDraw(TkWaylandDrawingContext *dcPtr);
MODULE_SCOPE TkWlRenderer *TkWaylandGetRenderer(Drawable drawable);
MODULE_SCOPE TkWlRenderer *TkWaylandGetRendererForMeasure(void);
MODULE_SCOPE void	TkWaylandWindowScaleChanged(TkWlWindow *wlWindow);
MODULE_SCOPE void        TkWaylandFlushConfigures(void);
MODULE_SCOPE int         tkWaylandServerDecorations;
MODULE_SCOPE void        tkWaylandInitClipMask(TkWindow *winPtr);

/*
 *----------------------------------------------------------------------
 *
 * GC Internals
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE GC   TkWaylandCreateGC(unsigned long valuemask, XGCValues *values);
MODULE_SCOPE void TkWaylandFreeGC(GC gc);
MODULE_SCOPE bool  TkWaylandGetGCValues(GC gc, unsigned long valuemask, XGCValues *values);
MODULE_SCOPE bool  TkWaylandChangeGC(GC gc, unsigned long valuemask, XGCValues *values);
MODULE_SCOPE bool  TkWaylandCopyGC(GC src, unsigned long valuemask, GC dst);

/*
 *----------------------------------------------------------------------
 *
 * Event Processing
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void TkWaylandProcessEvents(void);
MODULE_SCOPE void TkWaylandSetupCallbacks(TkWlWindow *wlWindow);
MODULE_SCOPE void TkWaylandClearCallbacks(TkWlWindow *wlWindow);
MODULE_SCOPE void Tk_WaylandSetupTkNotifier(void);
MODULE_SCOPE void TkWaylandQueueExposeEvent(TkWindow *winPtr, int x, int y,
					    int width, int height);
MODULE_SCOPE TkWindow *	TkWaylandGetContainer(TkWindow *winPtr);
MODULE_SCOPE void TkWaylandWakeup(void);
MODULE_SCOPE void TkWaylandPresentWindow(TkWlWindow *wlWindow);
MODULE_SCOPE void TkWaylandAddDamage(TkWlInfo *infoPtr, int x, int y,
			int width, int height);
MODULE_SCOPE int TkWaylandDisplayAllWindows(void);
MODULE_SCOPE KeySym TkWaylandGetKeysymFromScancode(int scancode);
void TkWaylandIbusSetCursorLocation(Tk_Window tkwin, int x, int y, int w, int h);

/*
 * Hit-testing and pointer-serial support for popup/menu dispatch.
 * Implemented in tkWaylandInit.c.
 */
MODULE_SCOPE TkWindow  *TkWaylandWindowAtPos(TkWlWindow *wlWindow,
					     int x, int y);
MODULE_SCOPE void        TkWaylandRegisterPointerListener(void);

/*
 * Post a virtual event (e.g. "<<MenuDone>>") to a Tk window's event
 * queue.  Used to defer Tk-level cleanup (menu unposting, etc.) from
 * Wayland protocol callbacks to the normal Tcl event loop.  Implemented
 * in tkWaylandInit.c.
 */
MODULE_SCOPE void TkWaylandPostVirtualEvent(TkWindow *winPtr,
					    const char *eventName);

/* XKB keyboard state for key translation. */
typedef struct {
    struct xkb_context *context;
    struct xkb_keymap *keymap;
    struct xkb_state *state;
    struct xkb_compose_table *compose_table;
    struct xkb_compose_state *compose_state;
    uint32_t modifiers_depressed;
    uint32_t modifiers_latched;
    uint32_t modifiers_locked;
    uint32_t group;
} TkXKBState;

/* Variable for IME. */
extern sd_bus *ibus_bus;
/*
 *----------------------------------------------------------------------
 *
 * Font Functions (from tkWaylandFont.c)
 *
 *----------------------------------------------------------------------
 */

/* Ensure all faces of a font are loaded into NanoVG and return primary ID. */
MODULE_SCOPE int EnsureNvgFont(WaylandFont *fontPtr, TkWlRenderer *vg);

/* Shape a string into a ShapedGlyphBuffer with full HarfBuzz + Bidi support. */
MODULE_SCOPE bool WaylandShaper_ShapeString(
    WaylandShaper     *shaper,
    WaylandFont       *fontPtr,
    const char        *source,
    int                numBytes,
    ShapedGlyphBuffer *buffer
);

/* Initialize a shaper structure. */
MODULE_SCOPE void WaylandShaper_Init(WaylandShaper *s);

/* Destroy a shaper structure and free resources. */
MODULE_SCOPE void WaylandShaper_Destroy(WaylandShaper *s);
MODULE_SCOPE void TkWaylandFontContextDestroyed(TkWlRenderer *vg);

/* Get the pixel size of a WaylandFont. */
MODULE_SCOPE int TkpGetFontPixelSize(Tk_Font tkfont);


/*
 *----------------------------------------------------------------------
 *
 * Color Conversion Utilities
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE TkWlColor TkWaylandPixelToColor(unsigned long pixel);
MODULE_SCOPE TkWlColor TkWaylandXColorToColor(XColor *xcolor);
MODULE_SCOPE void	TkWaylandSnapRect(TkWaylandDrawingContext *dcPtr,
			    float *x, float *y, float *w, float *h);

/* tkWaylandModern.c: the modern look of the classic widgets. */
MODULE_SCOPE int	TkWlModernLook(Tk_Window tkwin);
MODULE_SCOPE int	TkWlModernHighContrast(Tk_Window tkwin);
MODULE_SCOPE int	TkWlModernColor(Tk_Window tkwin, const char *name,
			    const char *className, TkWlColor *colorPtr);
MODULE_SCOPE int	TkWlModernIsDefault(Tk_Window tkwin, const char *value,
			    const char *name, const char *className,
			    const char *dflt);
MODULE_SCOPE void	TkWlModernBox(Tk_Window tkwin, Drawable d, int x, int y,
			    int w, int h, int inset, float radius, int surround,
			    const TkWlColor *fill, const TkWlColor *edge,
			    const TkWlColor *ring);
MODULE_SCOPE void	TkWlModernFill(Drawable d, float x, float y, float w,
			    float h, float radius, const TkWlColor *fill,
			    const TkWlColor *edge);
MODULE_SCOPE int	TkWaylandDrawModernField(Tk_Window tkwin, Drawable d,
			    const char *relief, const char *dRelief,
			    const char *bd, const char *dBd, const char *bg,
			    int focus);
MODULE_SCOPE int	TkWaylandDrawModernFrame(Tk_Window tkwin, Drawable d,
			    const char *relief, const char *dRelief,
			    const char *bd, const char *dBd,
			    int x, int y, int w, int h);
MODULE_SCOPE void	TkWlModernMark(Drawable d, float x, float y, float s,
			    int kind, TkWlColor color);
MODULE_SCOPE void TkWaylandRApplyGC(TkWlRenderer *r, GC gc);

/*
 *----------------------------------------------------------------------
 *
 * Keyboard Handling
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE bool  TkWaylandKeyInit();
MODULE_SCOPE void  TkWaylandKeyCleanup();
MODULE_SCOPE void  TkWaylandIbusFdClose(void);

/*
 * A descriptor that the Tcl notifier watches for the port.  Tcl watches a
 * copy (dup) of the descriptor, so that the number stays valid when the
 * owner of the descriptor (libwayland, libsystemd, GLib) closes it.  src,
 * dev, and ino tell whether the owner still has the same descriptor.
 */

typedef struct TkWlFdWatch {
    int src;			/* The descriptor of the owner, or -1. */
    int fd;			/* The copy that Tcl watches, or -1. */
    dev_t dev;
    ino_t ino;
} TkWlFdWatch;

#define TKWL_FD_WATCH_INIT {-1, -1, 0, 0}

MODULE_SCOPE void	TkWlTimeMark(const char *what);
MODULE_SCOPE void	TkWlNoteInput(uint32_t time, const char *what);
MODULE_SCOPE void	TkWlNoteInputCommit(void);
MODULE_SCOPE void	TkWlWatchFd(TkWlFdWatch *watch, int fd,
			    Tcl_FileProc *proc, void *clientData);
MODULE_SCOPE int	TkWlFdWatchIs(const TkWlFdWatch *watch, int fd);

/*
 * For tkTest.c, which tktest links outside the library: so it is not
 * MODULE_SCOPE.
 */

extern DLLEXPORT int	TkWlTestFdReuse(void);
extern DLLEXPORT Tcl_Obj *TkWlTestCursorTable(void);
extern DLLEXPORT int	TkWlTestKey(Tk_Window tkwin, int code, int mods);
extern DLLEXPORT int	TkWlTestScale(Tk_Window tkwin, int scale120);
MODULE_SCOPE void  TkWaylandTextInputFocus(Tk_Window tkwin, int focused);
MODULE_SCOPE void  TkWaylandTextInputCleanup(void);
extern DLLEXPORT Tcl_Obj *TkWlTestKeyboard(Tk_Window tkwin, const char *op,
			    int a, int b);
extern DLLEXPORT int	TkWlTestTouch(Tk_Window tkwin, const char *op,
			    int id, int x, int y);
extern DLLEXPORT Tcl_Obj *TkWlTestMenus(int done);
extern DLLEXPORT int	TkWlTestMenubar(Tk_Window tkwin, const char *op,
			    int x, int y);
extern DLLEXPORT int TkWlTestTextInput(Tk_Window tkwin, const char *op,
			    const char *arg);
MODULE_SCOPE void  TkWaylandUpdateKeyboardModifiers(int keyMods);
MODULE_SCOPE void  TkWaylandStoreText(TkWindow *winPtr, unsigned int codepoint);
char* TkWaylandGetStoredText(TkWindow *winPtr);
void TkWaylandSetStoredText(TkWindow *winPtr, const char *text);
MODULE_SCOPE void  TkWaylandClearStoredText(TkWindow *winPtr);

/*
 *----------------------------------------------------------------------
 *
 * Popup Support (wl_subsurface only)
 *
 *	Native Wayland subsurface primitive (tkWaylandPopup.c). This is the
 *	base object used by menus, combobox dropdowns, tooltips, and any
 *	other override-redirect surface. The TkWaylandPopup struct itself is
 *	opaque; all access goes through these functions.
 *
 *----------------------------------------------------------------------
 */

/* Lifecycle */
MODULE_SCOPE int   TkWaylandPopupInit(void);
MODULE_SCOPE void  TkWaylandPopupDestroyAll(void);
MODULE_SCOPE void  TkWaylandPopupSetMainWindow(TkWlWindow *window);
void Tk_InitWaylandPopupSupport(Tcl_Interp *interp);

/*
 * Create a subsurface popup.
 *
 *   parentWin  – Wayland window whose wl_surface is the parent.
 *   x, y        – position relative to parent surface (logical pixels).
 *   width, height – requested popup size.
 */
MODULE_SCOPE TkWaylandPopup *TkWaylandSubsurfaceCreate(
    TkWlWindow *parentWin,
    int x, int y, int width, int height);

/*
 * Create an xdg_popup next to an anchor rectangle of the parent window;
 * see tkWaylandPopup.c.
 */
#define TKWAYLAND_POPUP_AT	0	/* Top left corner at the anchor. */
#define TKWAYLAND_POPUP_BELOW	1	/* Below the anchor rectangle. */
#define TKWAYLAND_POPUP_BESIDE	2	/* Right of the anchor rectangle. */
MODULE_SCOPE TkWaylandPopup *TkWaylandXdgPopupCreate(
    TkWlWindow *parentWin, TkWaylandPopup *parentPopup, int place,
    int anchorX, int anchorY, int anchorW, int anchorH,
    int width, int height, uint32_t grabSerial, int shadow);
MODULE_SCOPE void TkWaylandPopupSetDoneProc(TkWaylandPopup *popup,
    void (*proc)(void *clientData), void *clientData);
MODULE_SCOPE int TkWaylandPopupIsXdg(TkWaylandPopup *popup);
MODULE_SCOPE int TkWaylandPopupIsShown(TkWaylandPopup *popup);
MODULE_SCOPE void TkWaylandPopupGetRequest(TkWaylandPopup *popup,
    int *xOut, int *yOut);

/* Destroy a popup. */
MODULE_SCOPE void TkWaylandPopupDestroy(TkWaylandPopup *popup);

/* Reconfigure a subsurface (move/resize). */
MODULE_SCOPE void TkWaylandSubsurfaceReconfigure(
    TkWaylandPopup *popup,
    int x, int y, int width, int height);

/* Place this subsurface above another (or above the parent). */
MODULE_SCOPE void TkWaylandSubsurfacePlaceAbove(
    TkWaylandPopup *popup, TkWaylandPopup *sibling);

/* Resize an existing subsurface popup (recreates renderer and buffer). */
MODULE_SCOPE int TkWaylandPopupResize(TkWaylandPopup *popup, int width, int height);

/* Rendering. */
MODULE_SCOPE TkWlRenderer *TkWaylandPopupGetRenderer(TkWaylandPopup *popup);
MODULE_SCOPE int          TkWaylandPopupBeginDraw(TkWaylandPopup *popup);
MODULE_SCOPE void         TkWaylandPopupEndDraw(TkWaylandPopup *popup);
MODULE_SCOPE void         TkWaylandPopupDrawBorderWithShadow(TkWaylandPopup *popup);
MODULE_SCOPE void         TkWaylandPopupPresentPixels(TkWaylandPopup *popup,
    const unsigned char *rgba, int srcW, int srcH);

/*
 * Override-redirect toplevels ("wm overrideredirect") are shown as
 * subsurfaces; implemented in tkWaylandWm.c.
 */
MODULE_SCOPE TkWaylandPopup *TkWaylandWmGetOverridePopup(TkWindow *winPtr);
MODULE_SCOPE Tk_Window    TkWaylandPointerTarget(int x, int y, Tk_Window tkwin);
MODULE_SCOPE void         TkWaylandPopupSetBorder(
    TkWaylandPopup *popup,
    int enabled,
    unsigned char r, unsigned char g, unsigned char b, unsigned char a,
    int shadow);

/* Query size and position. */
MODULE_SCOPE void TkWaylandPopupGetSize(TkWaylandPopup *popup, int *widthOut, int *heightOut);
MODULE_SCOPE void TkWaylandPopupGetPosition(TkWaylandPopup *popup, int *xOut, int *yOut);

/*
 *----------------------------------------------------------------------
 *
 * Menu Support
 *
 *	Dropdown/cascade menus are implemented as a stack of
 *	wl_subsurface-backed popups (TkWaylandSubsurfaceCreate) with empty
 *	input regions, so all pointer/keyboard input continues to arrive at
 *	the toplevel in toplevel-surface-local coordinates.  Those
 *	listeners call the Handle* functions below, which perform hit
 *	testing against the menu stack and dispatch to the appropriate
 *	TkMenu, or dismiss the stack on an outside click / Escape.
 *
 *	This design is self-contained: it does not depend on or interact
 *	with the per-window callbacks (registered elsewhere via
 *	TkWaylandSetupCallbacks).
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void TkWaylandMenuInit(void);
MODULE_SCOPE void TkWaylandMenubarForget(TkWindow *winPtr);
MODULE_SCOPE void TkWaylandMenubarMapped(TkWindow *winPtr);

/* Non-zero if one or more menu popups are currently posted. */
MODULE_SCOPE int  TkWaylandMenuPopupActive(void);
MODULE_SCOPE void TkWaylandMenuRedrawActive(void);

/*
 * Pointer/button management.
 * Scrolling support added: axis (wheel) handler and scroll state queries
 * for clipped menus.
 */
MODULE_SCOPE void TkWaylandMenuHandlePointerMotion(int x, int y);
MODULE_SCOPE void TkWaylandMenuHandlePointerButton(int x, int y,
                                   int button, int state);
MODULE_SCOPE void TkWaylandMenuHandlePointerAxis(int x, int y,
                                   double axisX, double axisY);
MODULE_SCOPE void TkWaylandMenuHandleEscape(void);

/* Scroll state - for menus clipped by window size */
MODULE_SCOPE int  TkWaylandMenuHandleScroll(int level, int delta);
MODULE_SCOPE int  TkWaylandMenuGetScrollInfo(int level,
                                   int *offsetPtr,
                                   int *contentHPtr,
                                   int *viewportHPtr);
MODULE_SCOPE int  TkWaylandMenuGetDepth(void);
MODULE_SCOPE void TkWaylandMenuPopToDepth(int depth);

/*
 * Minimum width of a toplevel with client-side (libdecor) decorations; see
 * ApplyPendingGeometry() in tkWaylandWm.c.
 */
#define TK_WAYLAND_CSD_MIN_WIDTH          180

#define TK_WAYLAND_MENU_SCROLL_ARROW_H     16
#define TK_WAYLAND_MENU_SCROLL_STEP        32
#define TK_WAYLAND_MENU_SCROLLBAR_WIDTH     6
#define TK_WAYLAND_MENU_SCROLL_EDGE_ZONE   22

/*
 * Returns and clears a one-shot flag set when the most recent button
 * press dismissed the menu stack via an outside click.  Whatever file
 * registers the mouse-button callback may call this to swallow that
 * click rather than also activating a widget underneath.
 */
MODULE_SCOPE int  TkWaylandMenuConsumeDismissClick(void);

/*
 * Additional menu functions for keyboard navigation.
 * These allow the key callback to route key events to the active menu
 * without involving IBus or normal focus.
 */
MODULE_SCOPE int TkWaylandMenuActive(void);
MODULE_SCOPE Tk_Window TkWaylandMenuGetTopmostWindow(void);

/*
 *----------------------------------------------------------------------
 *
 * Error Handling
 *
 *----------------------------------------------------------------------
 */


/*
 *----------------------------------------------------------------------
 *
 * Xlib Emulation Layer
 *
 *	The following functions provide an Xlib-compatible API over the
 *	Wayland/NanoVG backend.  They are implemented in tkWaylandXlib.c.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE Window XCreateSimpleWindow(
    Display     *display,
    Window       parent,
    int          x,
    int          y,
    unsigned int width,
    unsigned int height,
    unsigned int border_width,
    unsigned long border,
    unsigned long background);

MODULE_SCOPE int XDestroySubwindows(Display *display, Window window);
MODULE_SCOPE int XMapRaised(Display *display, Window window);
MODULE_SCOPE int XMapSubwindows(Display *display, Window window);
MODULE_SCOPE int XUnmapSubwindows(Display *display, Window window);
MODULE_SCOPE int XCirculateSubwindowsUp(Display *display, Window window);
MODULE_SCOPE int XCirculateSubwindowsDown(Display *display, Window window);
MODULE_SCOPE int XRestackWindows(Display *display, Window *windows, int nwindows);

MODULE_SCOPE void XSetWMName(Display *display, Window window, XTextProperty *text_prop);
MODULE_SCOPE void XSetWMIconName(Display *display, Window window, XTextProperty *text_prop);

/*
 *----------------------------------------------------------------------
 *
 * Functions from the tkUnix source tree
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE int Tktray_Init(Tcl_Interp *interp);
MODULE_SCOPE int SysNotify_Init(Tcl_Interp *interp);
MODULE_SCOPE int Cups_Init(Tcl_Interp *interp);
MODULE_SCOPE int TkWaylandAccessibility_Init(Tcl_Interp *interp);
MODULE_SCOPE  void       Icu_Init(Tcl_Interp* interp);
void TkWaylandMenuInit(void);

/*
 *----------------------------------------------------------------------
 *
 * Support for clipping subwindows.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void tkWaylandDrawClipMask(TkWindow* winPtr,
					TkWlWindow* wlWindow);
MODULE_SCOPE void tkWaylandInvalidateClipRects(TkWindow *winPtr);
MODULE_SCOPE void tkWaylandInvalidateClipRectsForTree(TkWindow *winPtr);
MODULE_SCOPE void TkWaylandExposeOverlapping(TkWindow *winPtr, int ox, int oy,
					     TkWindow *skipPtr, int rx, int ry,
					     int rw, int rh);
void updateClipRects(TkWindow* winPtr, TkWlWindow* wlWindow);
/*
 *----------------------------------------------------------------------
 *
 * Stub functions which are not declared elsewhere.
 *
 *----------------------------------------------------------------------
 */

MODULE_SCOPE void TkpSetCursor(Cursor cursor);

/*
 *----------------------------------------------------------------------
 *
 * Upper bound for the size of the feathering halo around an anti-aliased
 * shape.  NanoVG adds a 0.5 pixel halo around the floating point shape and
 * then adjusts the color of all pixels whose center is contained in the
 * expanded region.  But that can include pixels which are surprisingly
 * far from the floating point shape, especially when there is a very
 * sharp mitered join in a stroked path.  NanoVG does replace the miter
 * by a bevel if it is too sharp, but nonethless the bound is larger
 * than one would expect.
 *
 *----------------------------------------------------------------------
 */

#define AA_PAD 6

#endif /* _TkWaylandINT_H */

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
