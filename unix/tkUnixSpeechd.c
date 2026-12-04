/*
 * tkUnixSpeechd.c --
 *
 *	Loads libspeechd (Speech Dispatcher) at run time, so that Tk builds
 *	and starts on a system with no Speech Dispatcher.  TkSpeechdLoad
 *	opens the library on the first announcement and finds its five
 *	functions.  When the library or one of the functions is missing,
 *	TkSpeechdLoad returns 0 and Tk does not speak.  As with libnotify in
 *	tkUnixSysNotify.c, the library stays loaded until the process ends.
 *
 *	The environment variable TK_SPEECHD_LIBRARY names another file to
 *	load in place of libspeechd.  The tests use it to check the case of
 *	a missing library.
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#include "tkSpeechd.h"

TkSpeechdFns tkSpdFns = {NULL, NULL, NULL, NULL, NULL, NULL};

static int spdState = 0;	/* 0: not tried, 1: loaded, -1: missing. */
TCL_DECLARE_MUTEX(spdMutex)

/*
 *----------------------------------------------------------------------
 *
 * TkSpeechdLoad --
 *
 *	Opens libspeechd and finds its functions, on the first call.
 *
 * Results:
 *	1 if the functions are there, else 0.
 *
 * Side effects:
 *	Fills in tkSpdFns.
 *
 *----------------------------------------------------------------------
 */

int
TkSpeechdLoad(void)
{
    static const char *const spdLibs[] = {
	"libspeechd.so.2",
	"libspeechd.so",
	NULL
    };
    const char *override = getenv("TK_SPEECHD_LIBRARY");
    const char *one[2];
    const char *const *names = spdLibs;
    int i, result;

    Tcl_MutexLock(&spdMutex);
    if (spdState == 0) {
	spdState = -1;
	if (override != NULL && override[0] != '\0') {
	    one[0] = override;
	    one[1] = NULL;
	    names = one;
	}
	for (i = 0; names[i] != NULL; i++) {
	    Tcl_Obj *nameObj = Tcl_NewStringObj(names[i], TCL_INDEX_NONE);

	    Tcl_IncrRefCount(nameObj);
	    if (Tcl_LoadFile(NULL, nameObj, NULL, 0, NULL, &tkSpdFns.lib)
		    == TCL_OK) {
		Tcl_DecrRefCount(nameObj);
		break;
	    }
	    Tcl_DecrRefCount(nameObj);
	}
	if (tkSpdFns.lib != NULL) {
	    tkSpdFns.open = (fn_spd_open)
		    Tcl_FindSymbol(NULL, tkSpdFns.lib, "spd_open");
	    tkSpdFns.say = (fn_spd_say)
		    Tcl_FindSymbol(NULL, tkSpdFns.lib, "spd_say");
	    tkSpdFns.cancelAll = (fn_spd_cancel_all)
		    Tcl_FindSymbol(NULL, tkSpdFns.lib, "spd_cancel_all");
	    tkSpdFns.stopAll = (fn_spd_stop_all)
		    Tcl_FindSymbol(NULL, tkSpdFns.lib, "spd_stop_all");
	    tkSpdFns.close = (fn_spd_close)
		    Tcl_FindSymbol(NULL, tkSpdFns.lib, "spd_close");
	    if (tkSpdFns.open && tkSpdFns.say && tkSpdFns.cancelAll
		    && tkSpdFns.stopAll && tkSpdFns.close) {
		spdState = 1;
	    } else {
		Tcl_FSUnloadFile(NULL, tkSpdFns.lib);
		memset(&tkSpdFns, 0, sizeof(tkSpdFns));
	    }
	}
    }
    result = (spdState > 0);
    Tcl_MutexUnlock(&spdMutex);
    return result;
}

/*
 * Local Variables:
 * mode: c
 * c-basic-offset: 4
 * fill-column: 78
 * End:
 */
