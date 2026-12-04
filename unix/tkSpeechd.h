/*
 * tkSpeechd.h --
 *
 *	Loads libspeechd (Speech Dispatcher) at run time with dlopen, so
 *	that Tk starts on a system with no libspeechd.  The accessibility
 *	code of X11 and of Wayland includes this file.  Each spd_* call of
 *	that code goes through a pointer of this file.  TkSpeechdLoad opens
 *	the library once.  When the library or one of its functions is
 *	missing, TkSpeechdLoad returns 0 and Tk does not speak.
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#ifndef _TKSPEECHD
#define _TKSPEECHD

#include <dlfcn.h>
#include <libspeechd.h>

static __typeof__(spd_open) *tkSpdOpen;
static __typeof__(spd_say) *tkSpdSay;
static __typeof__(spd_cancel_all) *tkSpdCancelAll;
static __typeof__(spd_stop_all) *tkSpdStopAll;
static __typeof__(spd_close) *tkSpdClose;

/*
 *----------------------------------------------------------------------
 *
 * TkSpeechdLoad --
 *
 *	Opens libspeechd.so.2 and finds its functions, on the first call.
 *
 * Results:
 *	1 if the functions are there, else 0.
 *
 * Side effects:
 *	Sets the function pointers of this file.
 *
 *----------------------------------------------------------------------
 */

static int
TkSpeechdLoad(void)
{
    static int state = 0;	/* 0: not tried, 1: loaded, -1: missing. */
    void *lib;

    if (state != 0) {
	return state > 0;
    }
    state = -1;
    lib = dlopen("libspeechd.so.2", RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL) {
	return 0;
    }
    tkSpdOpen = (__typeof__(spd_open) *) dlsym(lib, "spd_open");
    tkSpdSay = (__typeof__(spd_say) *) dlsym(lib, "spd_say");
    tkSpdCancelAll = (__typeof__(spd_cancel_all) *) dlsym(lib, "spd_cancel_all");
    tkSpdStopAll = (__typeof__(spd_stop_all) *) dlsym(lib, "spd_stop_all");
    tkSpdClose = (__typeof__(spd_close) *) dlsym(lib, "spd_close");
    if (!tkSpdOpen || !tkSpdSay || !tkSpdCancelAll || !tkSpdStopAll
	    || !tkSpdClose) {
	dlclose(lib);
	return 0;
    }
    state = 1;
    return 1;
}

#define spd_open	(*tkSpdOpen)
#define spd_say		(*tkSpdSay)
#define spd_cancel_all	(*tkSpdCancelAll)
#define spd_stop_all	(*tkSpdStopAll)
#define spd_close	(*tkSpdClose)

#endif /* _TKSPEECHD */
