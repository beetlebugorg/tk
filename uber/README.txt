Tcl/Tk uber build @TAG@ (@PLATFORM@)
====================================

This archive has a pre-release build of Tcl 9.1 and Tk 9.2a0 with the
changes of the beetlebugorg forks of Tcl and Tk. It is a test build.
Do not use it in production.

The Tcl part is the "uber" branch of beetlebugorg/tcl: upstream Tcl
with speed changes. The Tk part is the "uber" branch of beetlebugorg/tk:
upstream Tk with speed changes and the Wayland port. The release notes
on GitHub list each pull request in the build.

Contents
--------

  bin/            tclsh9.1 and wish9.2 (also "tclsh" and "wish" links)
  lib/            the shared libraries and the script libraries
  include/        the C headers
  wayland/        Linux only: a second Tk, built for Wayland (no X11)
  README.txt      this file

On Windows, the programs are bin\tclsh91.exe and bin\wish92.exe.

Run wish
--------

Unpack the archive in any folder. The programs find their libraries
relative to their own location.

  Linux (X11):      tcltk/bin/wish9.2
  Linux (Wayland):  tcltk/wayland/bin/wish9.2
  macOS (Aqua):     tcltk/bin/wish9.2
  Windows:          tcltk\bin\wish92.exe

To do a check of the version, type this in wish:

  puts [info patchlevel]; puts [package require Tk]

On macOS, the files are not notarized. Remove the quarantine flag first:

  xattr -dr com.apple.quarantine tcltk

The Linux builds need the system libraries of X11 (or of Wayland,
libdecor, EGL, and GLES for the Wayland Tk), fontconfig, harfbuzz,
CUPS, ATK, and speech-dispatcher.

Wayland settings
----------------

The Wayland Tk reads these environment variables:

  TK_WAYLAND_RENDERER=gl    draw with OpenGL ES (the default; Tk uses
                            the CPU when GL cannot start)
  TK_WAYLAND_RENDERER=cpu   draw with the CPU only
  TK_COLOR_SCHEME=dark      use the dark colors of the theme
  TK_COLOR_SCHEME=light     use the light colors of the theme

With no TK_COLOR_SCHEME, Tk uses the color scheme of the desktop.

Example:

  TK_WAYLAND_RENDERER=cpu TK_COLOR_SCHEME=dark tcltk/wayland/bin/wish9.2

Source
------

  Tk:  https://github.com/beetlebugorg/tk  (tag @TAG@)
  Tcl: https://github.com/beetlebugorg/tcl (commit @TCLSHA@)

Tcl and Tk are under the Tcl/Tk license (BSD style). See the file
"license.terms" in each source tree.
