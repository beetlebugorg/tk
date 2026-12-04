#
# "modern" theme: the look of Tk on Wayland.
#
# The elements are in wayland/ttkWaylandTheme.c.  This file gives the
# colors, the space, and the states.  It also gives the classic widgets
# the same colors through the option database, and follows the light or
# dark color scheme of the desktop.
#
# The values come from the modern theme of ztk: the colors below, a
# radius of 6, a focus ring of 2 pixels, and the spacing scale 2, 4, 8,
# 12, 16.
#

namespace eval ttk::theme::modern {
    variable scheme light

    # Each palette has the colors of the theme.  A color with alpha in
    # the theme is here as the color over the background.
    variable palette
    array set palette {
	light,bg		"#f5f5f7"
	light,fg		"#1d1d1f"
	light,muted		"#6e6e73"
	light,accent		"#2563eb"
	light,accentfg		"#ffffff"
	light,accenthover	"#1d4ed8"
	light,border		"#c7c7cc"
	light,field		"#ffffff"
	light,ring		"#7aa2f7"
	light,knob		"#ffffff"
	light,thumb		"#98989a"
	light,thumbhover	"#6e6e6f"
	light,track		"#e9e9eb"
	light,hover		"#ebebed"

	dark,bg			"#1e1e1e"
	dark,fg			"#f2f2f2"
	dark,muted		"#a0a0a5"
	dark,accent		"#4c8dff"
	dark,accentfg		"#0b1220"
	dark,accenthover	"#6aa0ff"
	dark,border		"#48484a"
	dark,field		"#2a2a2c"
	dark,ring		"#7aa2f7"
	dark,knob		"#f2f2f2"
	dark,thumb		"#787878"
	dark,thumbhover		"#a5a5a5"
	dark,track		"#2e2e2e"
	dark,hover		"#333335"
    }
}

# ttk::theme::modern::color NAME --
#	The color NAME of the palette of the current scheme.

proc ttk::theme::modern::color {name} {
    variable palette
    variable scheme
    return $palette($scheme,$name)
}

# ttk::theme::modern::Settings --
#	The styles of the theme, with the colors of the current scheme.

proc ttk::theme::modern::Settings {} {
    foreach name {bg fg muted accent accentfg accenthover border field
	    ring knob thumb thumbhover track hover} {
	set c($name) [color $name]
    }

    ttk::style theme settings modern {
	ttk::style configure . \
	    -background $c(bg) \
	    -foreground $c(fg) \
	    -bordercolor $c(border) \
	    -darkcolor $c(border) \
	    -lightcolor $c(border) \
	    -troughcolor $c(track) \
	    -fieldbackground $c(field) \
	    -insertcolor $c(fg) \
	    -selectbackground $c(accent) \
	    -selectforeground $c(accentfg) \
	    -focuscolor $c(ring) \
	    -focusthickness 0 \
	    -radius 6 \
	    -ringcolor {} \
	    -surroundcolor $c(bg) \
	    -font TkDefaultFont
	ttk::style map . \
	    -foreground [list disabled $c(muted)] \
	    -selectbackground [list !focus $c(accent)] \
	    -selectforeground [list !focus $c(accentfg)]

	# The layouts of clam mark a border with "-border 1": ttk draws such
	# an element after its children.  The round elements fill their
	# parcel, so they must come first: these layouts have no such mark.
	ttk::style layout TButton {
	    Button.border -sticky nswe -children {
		Button.padding -sticky nswe -children {
		    Button.label -sticky nswe
		}
	    }
	}
	ttk::style layout TEntry {
	    Entry.field -sticky nswe -children {
		Entry.padding -sticky nswe -children {
		    Entry.textarea -sticky nswe
		}
	    }
	}
	ttk::style layout Treeview {
	    Treeview.field -sticky nswe -children {
		Treeview.padding -sticky nswe -children {
		    Treeview.treearea -sticky nswe
		}
	    }
	}
	ttk::style layout TCombobox {
	    Combobox.field -sticky nswe -children {
		Modern.downchevron -side right -sticky ns
		Combobox.padding -sticky nswe -children {
		    Combobox.textarea -sticky nswe
		}
	    }
	}
	ttk::style layout TSpinbox {
	    Spinbox.field -sticky nswe -children {
		null -side right -sticky ns -children {
		    Spinbox.uparrow -side top -sticky nswe
		    Spinbox.downarrow -side bottom -sticky nswe
		}
		Spinbox.padding -sticky nswe -children {
		    Spinbox.textarea -sticky nswe
		}
	    }
	}
	ttk::style layout TNotebook.Tab {
	    Notebook.tab -sticky nswe -children {
		Modern.underline -sticky nswe -children {
		    Notebook.padding -sticky nswe -children {
			Notebook.label -sticky nswe
		    }
		}
	    }
	}

	# The focus ring shows only when a key moved the focus: the state
	# user1 (see FocusVisible below).
	set ring [list {focus user1} $c(ring)]

	ttk::style configure TButton \
	    -anchor center -width -9 -padding {12 4} \
	    -background $c(field) -relief flat
	ttk::style map TButton \
	    -background [list disabled $c(bg) pressed $c(accent)] \
	    -foreground [list disabled $c(muted) pressed $c(accentfg)] \
	    -bordercolor [list pressed $c(accent) active $c(accent)] \
	    -ringcolor $ring
	ttk::style configure Accent.TButton \
	    -background $c(accent) -foreground $c(accentfg) \
	    -bordercolor $c(accent)
	ttk::style map Accent.TButton \
	    -background [list pressed $c(accenthover) active $c(accenthover)] \
	    -bordercolor [list pressed $c(accenthover) active $c(accenthover)]

	ttk::style configure Toolbutton -padding {8 4} -background $c(bg) \
	    -bordercolor $c(bg)
	ttk::style map Toolbutton \
	    -background [list pressed $c(accent) selected $c(accent) \
		    active $c(hover)] \
	    -foreground [list pressed $c(accentfg) selected $c(accentfg)] \
	    -bordercolor [list active $c(hover)] \
	    -ringcolor $ring

	ttk::style configure TMenubutton -padding {12 4} \
	    -background $c(field) -arrowcolor $c(muted)
	ttk::style map TMenubutton \
	    -bordercolor [list active $c(accent)] \
	    -ringcolor $ring

	foreach style {TEntry TCombobox TSpinbox} {
	    ttk::style configure $style -padding {8 4} -ringgap 0 \
		-arrowcolor $c(muted) -background $c(bg)
	    ttk::style map $style \
		-bordercolor [list focus $c(accent) active $c(accent)] \
		-fieldbackground [list readonly $c(field) disabled $c(bg)] \
		-ringcolor [list focus $c(ring)]
	}
	ttk::style configure ComboboxPopdownFrame -relief flat \
	    -bordercolor $c(border)

	foreach style {TCheckbutton TRadiobutton} {
	    ttk::style configure $style -padding 2 \
		-indicatorbackground $c(field) -indicatorcolor $c(accent) \
		-indicatorforeground $c(accentfg) \
		-indicatormargin {0 0 8 0}
	    ttk::style map $style \
		-bordercolor [list active $c(accent)]
	}

	ttk::style configure TLabel -padding 2
	ttk::style configure TLabelframe -padding 8 -radius 10 \
	    -background $c(bg) -ringwidth 0 -ringgap 0
	ttk::style configure TLabelframe.Label -foreground $c(fg)
	ttk::style configure TFrame -background $c(bg)

	ttk::style configure TNotebook -padding {8 4 8 8} -tabmargins {4 0} \
	    -background $c(bg) -ringwidth 0 -ringgap 0
	ttk::style configure TNotebook.Tab -padding {12 6} \
	    -background $c(bg) -foreground $c(muted) \
	    -bordercolor $c(bg) -lightcolor $c(bg) -darkcolor $c(bg)
	ttk::style map TNotebook.Tab \
	    -foreground [list selected $c(fg) active $c(fg) \
		    disabled $c(muted)] \
	    -underlinecolor [list selected $c(accent)] \
	    -background [list selected $c(bg)]

	# The scroll bars of the theme: a thin thumb with round ends, no
	# arrows, and a trough that shows on hover.
	ttk::style configure TScrollbar -width 10 -height 10 -arrowsize 10 \
	    -background $c(thumb) -inset 2 -bordercolor {} \
	    -troughcolor $c(bg)
	ttk::style map TScrollbar \
	    -background [list pressed $c(thumbhover) active $c(thumbhover)] \
	    -troughcolor [list hover $c(track)]
	ttk::style layout Vertical.TScrollbar {
	    Vertical.Scrollbar.trough -sticky ns -children {
		Vertical.Scrollbar.thumb -sticky nswe
	    }
	}
	ttk::style layout Horizontal.TScrollbar {
	    Horizontal.Scrollbar.trough -sticky we -children {
		Horizontal.Scrollbar.thumb -sticky nswe
	    }
	}
	ttk::style configure TScale -slidercolor $c(knob) \
	    -sliderbordercolor $c(border) -troughcolor $c(border) \
	    -troughthickness 4 -sliderlength 16 -sliderthickness 16
	ttk::style map TScale -sliderbordercolor [list active $c(accent)]

	ttk::style configure TProgressbar -background $c(accent) \
	    -troughcolor $c(track) -thickness 8 -troughthickness 8

	ttk::style configure Treeview -background $c(field) \
	    -fieldbackground $c(field) -foreground $c(fg) -ringgap 0
	ttk::style map Treeview \
	    -background [list selected $c(accent)] \
	    -foreground [list selected $c(accentfg)] \
	    -bordercolor [list focus $c(accent)] \
	    -ringcolor [list focus $c(ring)]
	ttk::style configure Item -padding {8 4}
	ttk::style configure Heading -padding {8 4} -background $c(bg) \
	    -foreground $c(muted) -relief flat
	ttk::style map Heading -background [list active $c(hover)]

	ttk::style configure TSeparator -background $c(border)
	ttk::style configure Sash -sashthickness 6 -gripcount 0 \
	    -background $c(bg)
    }
}

# ttk::theme::modern::FocusVisible --
#	The focus ring shows only after a key moved the focus.  A press of
#	a button of the pointer hides it.  <<TraverseIn>> comes from
#	tk::TabToWindow when Tab moves the focus.

proc ttk::theme::modern::FocusVisible {w on} {
    if {[winfo exists $w] && ![catch {$w instate !user1}]} {
	$w state [expr {$on ? "user1" : "!user1"}]
    }
}

# ttk::theme::modern::BindFocus --
#	Add the bindings of FocusVisible to the tag "all", once.

proc ttk::theme::modern::BindFocus {} {
    foreach {event on} {<<TraverseIn>> 1 <FocusOut> 0 <ButtonPress> 0} {
	if {![string match *FocusVisible* [bind all $event]]} {
	    bind all $event [list +ttk::theme::modern::FocusVisible %W $on]
	}
    }
}
ttk::theme::modern::BindFocus

# ttk::theme::modern::Classic --
#	The colors of the classic widgets, in the option database at the
#	priority widgetDefault, so that each option of a script or of a
#	resource file still wins.  Only colors: the sizes of the classic
#	widgets stay as they are.

proc ttk::theme::modern::Classic {} {
    foreach name {bg fg muted accent accentfg border field ring track
	    hover thumb thumbhover knob} {
	set c($name) [color $name]
    }
    foreach {pattern value} [list \
	    *background $c(bg) \
	    *foreground $c(fg) \
	    *activeBackground $c(hover) \
	    *activeForeground $c(fg) \
	    *disabledForeground $c(muted) \
	    *highlightBackground $c(bg) \
	    *highlightColor $c(ring) \
	    *selectBackground $c(accent) \
	    *selectForeground $c(accentfg) \
	    *insertBackground $c(fg) \
	    *troughColor $c(track) \
	    *selectColor $c(field) \
	    *readonlyBackground $c(bg) \
	    *disabledBackground $c(bg) \
	    *buttonBackground $c(field) \
	    *Entry.background $c(field) \
	    *Spinbox.background $c(field) \
	    *Listbox.background $c(field) \
	    *Text.background $c(field) \
	    *Canvas.background $c(field) \
	    *Button.background $c(field) \
	    *Menubutton.background $c(field) \
	    *Menu.background $c(field) \
	    *Menu.activeBackground $c(accent) \
	    *Menu.activeForeground #ffffff \
	    *modernLook 1 \
	    *surroundColor $c(bg) \
	    *borderColor $c(border) \
	    *accentColor $c(accent) \
	    *accentForeground #ffffff \
	    *ringColor $c(ring) \
	    *hoverColor $c(hover) \
	    *fieldColor $c(field) \
	    *chevronColor $c(muted) \
	    *thumbColor $c(thumb) \
	    *thumbHoverColor $c(thumbhover) \
	    *trackColor $c(track) \
	    *knobColor $c(knob) \
	    *Menu.selectColor $c(fg) \
	    *Scrollbar.background $c(thumb) \
	    *Scrollbar.activeBackground $c(thumbhover) \
	    *Scale.troughColor $c(border) \
	    *Scale.activeBackground $c(accent)] {
	option add $pattern $value widgetDefault
    }
}

# ttk::theme::modern::Scheme --
#	The color scheme of the desktop: "dark" or "light".  The variable
#	TK_COLOR_SCHEME of the environment wins.  Else it is the setting
#	color-scheme of the settings portal of the desktop, read with
#	busctl when the program is there (1 is dark).  Else it is light.

proc ttk::theme::modern::Scheme {} {
    global env
    if {[info exists env(TK_COLOR_SCHEME)]} {
	if {$env(TK_COLOR_SCHEME) in {dark light}} {
	    return $env(TK_COLOR_SCHEME)
	}
    }
    if {[interp issafe] || [auto_execok busctl] eq ""} {
	return light
    }
    if {[catch {exec busctl --user --timeout=1 call \
	    org.freedesktop.portal.Desktop /org/freedesktop/portal/desktop \
	    org.freedesktop.portal.Settings ReadOne ss \
	    org.freedesktop.appearance color-scheme 2>/dev/null} out]} {
	return light
    }
    if {[lindex $out end] eq "1"} {
	return dark
    }
    return light
}

# ttk::theme::modern::setScheme SCHEME --
#	Use the colors of SCHEME ("light" or "dark").  The ttk widgets
#	change at once.  The option database changes for classic widgets
#	that come later.

proc ttk::theme::modern::setScheme {name} {
    variable scheme
    if {$name ni {light dark}} {
	return -code error "bad scheme \"$name\": must be dark or light"
    }
    set scheme $name
    Settings
    Classic
    Retint .
    return $scheme
}

# ttk::theme::modern::Retint W --
#	Give W and the classic widgets in it the colors of the option
#	database, for each color option that still has its value of the
#	option database or of the widget.  Each option that a script set
#	stays.  The ttk widgets take the colors from their styles.

proc ttk::theme::modern::Retint {w} {
    variable last
    if {[catch {$w instate !disabled}] && ![catch {$w configure} specs]} {
	foreach spec $specs {
	    if {[llength $spec] != 5} {
		continue
	    }
	    lassign $spec opt name class dflt value
	    if {![string match *olor* $class]
		    && $class ni {Background Foreground}} {
		continue
	    }
	    set new [option get $w $name $class]
	    if {$new eq ""} {
		continue
	    }
	    if {$value eq $dflt || ([info exists last($w,$opt)]
		    && $value eq $last($w,$opt))} {
		catch {$w configure $opt $new}
		set last($w,$opt) $new
	    }
	}
    }
    foreach child [winfo children $w] {
	Retint $child
    }
}

# tk::colorscheme --
#	With no argument, the color scheme in use: "light" or "dark".  With
#	one, use that scheme.

proc ::tk::colorscheme {args} {
    if {[llength $args] > 1} {
	return -code error "wrong # args: should be \"tk::colorscheme ?scheme?\""
    }
    if {[llength $args] == 1} {
	return [ttk::theme::modern::setScheme [lindex $args 0]]
    }
    return $::ttk::theme::modern::scheme
}

set ttk::theme::modern::scheme [ttk::theme::modern::Scheme]
ttk::theme::modern::Settings
ttk::theme::modern::Classic
if {[winfo exists .]} {
    ttk::theme::modern::Retint .
}
