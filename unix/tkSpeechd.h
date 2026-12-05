/*
 * tkSpeechd.h --
 *
 *	Declarations of the part of libspeechd (Speech Dispatcher) that the
 *	accessibility code of X11 and of Wayland uses.  Tk loads the library
 *	at run time (tkUnixSpeechd.c), so neither the build nor the start of
 *	Tk needs Speech Dispatcher.  The values are those of libspeechd.h
 *	and speechd_types.h.
 *
 * See the file "license.terms" for information on usage and redistribution
 * of this file, and for a DISCLAIMER OF ALL WARRANTIES.
 */

#ifndef _TKSPEECHD
#define _TKSPEECHD

#include "tkInt.h"

/*
 * A connection of libspeechd.  Tk uses only pointers to it.
 */

typedef struct TkSpdConnection TkSpdConnection;

#define TKSPD_MODE_THREADED	1	/* SPD_MODE_THREADED */
#define TKSPD_IMPORTANT		1	/* SPD_IMPORTANT */

typedef TkSpdConnection *(*fn_spd_open)(const char *clientName,
			const char *connectionName, const char *userName,
			int mode);
typedef int	(*fn_spd_say)(TkSpdConnection *connection, int priority,
			const char *text);
typedef int	(*fn_spd_cancel_all)(TkSpdConnection *connection);
typedef int	(*fn_spd_stop_all)(TkSpdConnection *connection);
typedef void	(*fn_spd_close)(TkSpdConnection *connection);

/*
 * The functions of libspeechd.  TkSpeechdLoad fills them in.
 */

typedef struct {
    Tcl_LoadHandle lib;		/* The library, or NULL. */
    fn_spd_open open;
    fn_spd_say say;
    fn_spd_cancel_all cancelAll;
    fn_spd_stop_all stopAll;
    fn_spd_close close;
} TkSpeechdFns;

MODULE_SCOPE TkSpeechdFns tkSpdFns;
MODULE_SCOPE int	TkSpeechdLoad(void);

#endif /* _TKSPEECHD */
