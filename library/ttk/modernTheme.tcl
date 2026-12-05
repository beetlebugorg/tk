#
# "modern" theme: the look of Tk on Wayland.
#
# The elements are in wayland/ttkWaylandTheme.c.  This file gives the
# colors, the space, and the states.  It also gives the classic widgets
# the same colors through the option database, and follows the light or
# dark color scheme of the desktop.
#
# The colors are the palette of the theme, shared with ztk: a warm neutral
# ramp (OKLCH hue 85) and a teal accent (hue 222), in four sets: light,
# dark, and a high contrast set of each.  Each pair of colors that carries
# text or marks a control passes WCAG 2.2 AA (the high contrast sets AAA).
# The radius is 6, the focus ring 2 pixels (3 in high contrast), and the
# spacing scale 2, 4, 8, 12, 16.
#
# The theme follows the appearance settings of the desktop: the color
# scheme, more contrast, the accent color, and reduced motion.  On Wayland
# ::tk::wayland::appearance reads them from the settings portal.
#

namespace eval ttk::theme::modern {
    variable scheme light	;# light or dark
    variable contrast 0		;# 1: the high contrast set
    variable accent {}		;# The accent color of the desktop, or {}
    variable reducedMotion 0	;# 1: the desktop asks for less motion
    variable fieldPadding 8	;# The padding at the sides of the text of a field

    # The palette: one dict of colors for each set.  A color with alpha
    # in ztk is here as the color over the background.  ringwidth and
    # ringoffset are the width of the focus ring and the gap between the
    # ring and the control.
    variable palette {
	light {
	    bg             #f4f2ef
	    surface        #fdfcf8
	    field          #fdfcf8
	    raised         #fffefb
	    chrome         #eae8e4
	    hover          #eae8e4
	    pressed        #e1dfdb
	    track          #edebe7
	    fg             #201e1a
	    muted          #6b6862
	    border         #c9c7c2
	    borderstrong   #88857f
	    accent         #397b91
	    accenthover    #2e7187
	    accentpressed  #22677c
	    accentfg       #fffdfa
	    accentsoft     #d2ddde
	    ring           #5394ab
	    selectbg       #b4e0f0
	    selectfg       #201e1a
	    disabledfg     #6c6963
	    disabledbg     #eeede9
	    menubg         #fffefb
	    menuhover      #eae8e4
	    tipbg          #302e29
	    tipfg          #f8f7f3
	    thumb          #8a8781
	    thumbhover     #6d6a64
	    knob           #fffefc
	    success        #428252
	    successfg      #fffdfa
	    warning        #9c6b2c
	    warningfg      #fffdfa
	    danger         #ac6058
	    dangerfg       #fffdfa
	    white          #fffdfa
	    ink            #13110e
	    ringwidth      2
	    ringoffset     2
	}
	dark {
	    bg             #1a1814
	    surface        #211f1b
	    field          #211f1b
	    raised         #272521
	    chrome         #14120f
	    hover          #302e29
	    pressed        #373530
	    track          #25231e
	    fg             #edebe7
	    muted          #bebbb6
	    border         #43413c
	    borderstrong   #7a7771
	    accent         #2f7287
	    accenthover    #35788d
	    accentpressed  #3c7d94
	    accentfg       #fffdfa
	    accentsoft     #203134
	    ring           #90d3eb
	    selectbg       #153e4b
	    selectfg       #edebe7
	    disabledfg     #96938d
	    disabledbg     #23211d
	    menubg         #272521
	    menuhover      #35332e
	    tipbg          #e0ded9
	    tipfg          #201e1a
	    thumb          #706d67
	    thumbhover     #8d8a84
	    knob           #f0eeea
	    success        #7cbe8a
	    successfg      #13110e
	    warning        #daa668
	    warningfg      #13110e
	    danger         #ec9a90
	    dangerfg       #13110e
	    white          #fffdfa
	    ink            #13110e
	    ringwidth      2
	    ringoffset     2
	}
	hc-light {
	    bg             #fdfcf8
	    surface        #fffefd
	    field          #fffefd
	    raised         #fffefd
	    chrome         #fdfcf8
	    hover          #f0eeea
	    pressed        #eae8e4
	    track          #fdfcf8
	    fg             #080705
	    muted          #524f4a
	    border         #77746e
	    borderstrong   #6f6c66
	    accent         #185f74
	    accenthover    #07556a
	    accentpressed  #004b5e
	    accentfg       #fffdfa
	    accentsoft     #d4e0e0
	    ring           #004355
	    selectbg       #185f74
	    selectfg       #fffdfa
	    disabledfg     #6f6c66
	    disabledbg     #fdfcf8
	    menubg         #fffefd
	    menuhover      #f0eeea
	    tipbg          #080705
	    tipfg          #fdfcf8
	    thumb          #77746e
	    thumbhover     #5a5852
	    knob           #fffefc
	    success        #236436
	    successfg      #fffdfa
	    warning        #7c4e02
	    warningfg      #fffdfa
	    danger         #8a423b
	    dangerfg       #fffdfa
	    white          #fffdfa
	    ink            #13110e
	    ringwidth      3
	    ringoffset     2
	}
	hc-dark {
	    bg             #0a0906
	    surface        #0c0b08
	    field          #0c0b08
	    raised         #0f0d0a
	    chrome         #0a0906
	    hover          #262420
	    pressed        #302e29
	    track          #0a0906
	    fg             #fcfaf6
	    muted          #d2d0cb
	    border         #7d7a74
	    borderstrong   #98958f
	    accent         #76b8d0
	    accenthover    #6dafc6
	    accentpressed  #65a7be
	    accentfg       #13110e
	    accentsoft     #283a3f
	    ring           #9cdff7
	    selectbg       #76b8d0
	    selectfg       #13110e
	    disabledfg     #8d8a84
	    disabledbg     #0a0906
	    menubg         #0f0d0a
	    menuhover      #262420
	    tipbg          #fcfaf6
	    tipfg          #080705
	    thumb          #98958f
	    thumbhover     #b6b4af
	    knob           #080705
	    success        #98daa5
	    successfg      #13110e
	    warning        #f6c183
	    warningfg      #13110e
	    danger         #ffbab1
	    dangerfg       #13110e
	    white          #fffdfa
	    ink            #13110e
	    ringwidth      3
	    ringoffset     2
	}
    }
}

namespace eval ::ttk::theme::modern::okl {
    variable pi [expr {acos(-1.0)}]

    proc lin2s {x} {
        expr {$x <= 0.0031308 ? 12.92 * $x : 1.055 * pow($x, 1 / 2.4) - 0.055}
    }
    proc s2lin {x} {
        expr {$x <= 0.04045 ? $x / 12.92 : pow(($x + 0.055) / 1.055, 2.4)}
    }
    # OKLab to linear sRGB.
    proc lab2lin {L a b} {
        set l_ [expr {$L + 0.3963377774 * $a + 0.2158037573 * $b}]
        set m_ [expr {$L - 0.1055613458 * $a - 0.0638541728 * $b}]
        set s_ [expr {$L - 0.0894841775 * $a - 1.2914855480 * $b}]
        set l [expr {$l_ * $l_ * $l_}]
        set m [expr {$m_ * $m_ * $m_}]
        set s [expr {$s_ * $s_ * $s_}]
        list [expr {4.0767416621 * $l - 3.3077115913 * $m + 0.2309699292 * $s}] \
             [expr {-1.2684380046 * $l + 2.6097574011 * $m - 0.3413193965 * $s}] \
             [expr {-0.0041960863 * $l - 0.7034186147 * $m + 1.7076147010 * $s}]
    }
    proc cbrt {v} {
        expr {$v < 0 ? -pow(-$v, 1.0 / 3) : pow($v, 1.0 / 3)}
    }
    # Hex to OKLCH: a list of L, C, and hue in degrees.
    proc hex2lch {x} {
        variable pi
        scan $x "#%2x%2x%2x" r g b
        set r [s2lin [expr {$r / 255.0}]]
        set g [s2lin [expr {$g / 255.0}]]
        set b [s2lin [expr {$b / 255.0}]]
        set l [cbrt [expr {0.4122214708 * $r + 0.5363325363 * $g + 0.0514459929 * $b}]]
        set m [cbrt [expr {0.2119034982 * $r + 0.6806995451 * $g + 0.1073969566 * $b}]]
        set s [cbrt [expr {0.0883024619 * $r + 0.2817188376 * $g + 0.6299787005 * $b}]]
        set L [expr {0.2104542553 * $l + 0.7936177850 * $m - 0.0040720468 * $s}]
        set A [expr {1.9779984951 * $l - 2.4285922050 * $m + 0.4505937099 * $s}]
        set B [expr {0.0259040371 * $l + 0.7827717662 * $m - 0.8086757660 * $s}]
        set h [expr {fmod(atan2($B, $A) * (180.0 / $pi), 360.0)}]
        if {$h < 0} { set h [expr {$h + 360.0}] }
        list $L [expr {hypot($A, $B)}] $h
    }
    proc lch2lin {L C h} {
        variable pi
        set hr [expr {$h * ($pi / 180.0)}]
        lab2lin $L [expr {$C * cos($hr)}] [expr {$C * sin($hr)}]
    }
    proc ingamut {rgb} {
        foreach v $rgb {
            if {$v < -1e-6 || $v > 1 + 1e-6} { return 0 }
        }
        return 1
    }
    # OKLCH to hex.  Out of gamut: keep L and hue, cut the chroma.
    proc oklch {L C h} {
        set rgb [lch2lin $L $C $h]
        if {![ingamut $rgb]} {
            set lo 0.0
            set hi $C
            for {set i 0} {$i < 24} {incr i} {
                set mid [expr {($lo + $hi) / 2}]
                if {[ingamut [lch2lin $L $mid $h]]} { set lo $mid } else { set hi $mid }
            }
            set rgb [lch2lin $L $lo $h]
        }
        set out #
        foreach v $rgb {
            set v [lin2s [expr {min(1.0, max(0.0, $v))}]]
            append out [format %02x [expr {int(min(1.0, max(0.0, $v)) * 255 + 0.5)}]]
        }
        return $out
    }
    # WCAG 2.x relative luminance and contrast ratio.
    proc lum {x} {
        scan $x "#%2x%2x%2x" r g b
        expr {0.2126 * [s2lin [expr {$r / 255.0}]] + 0.7152 * [s2lin [expr {$g / 255.0}]]
              + 0.0722 * [s2lin [expr {$b / 255.0}]]}
    }
    proc cr {a b} {
        set la [lum $a]
        set lb [lum $b]
        if {$la < $lb} { lassign [list $lb $la] la lb }
        expr {($la + 0.05) / ($lb + 0.05)}
    }
    proc step {L d} {
        expr {round(($L + $d) * 10000) / 10000.0}
    }
}

# accentPalette --
#
#	Makes the accent colors of one scheme from a system accent color.
#	rgb: "#rrggbb".  scheme: light, dark, hc-light, or hc-dark.
#	Returns a dict: accent accenthover accentpressed accentfg ring
#	selectbg selectfg.  Gives an error if no lightness passes.

proc ::ttk::theme::modern::accentPalette {rgb {scheme light}} {
    variable palette
    set base [dict get $palette $scheme]
    foreach k {bg surface raised white ink} { set $k [dict get $base $k] }
    set basefg [dict get $base fg]
    set hc [string match hc-* $scheme]
    set dark [string match *dark $scheme]
    lassign [okl::hex2lch $rgb] Lu Cu h
    # Hover and pressed: darker in light and in HC, lighter in dark.
    lassign [dict get {light {-0.035 -0.07} dark {0.02 0.04}
        hc-light {-0.035 -0.07} hc-dark {-0.03 -0.055}} $scheme] dH dP
    # A 2 px gap of bg between ring and control: light and HC.
    set gap [expr {$scheme ne "dark"}]
    set fgmin [expr {$hc ? 7.0 : 4.5}]
    set grid {}
    for {set i 0} {$i < 313} {incr i} {
        lappend grid [expr {round((0.20 + $i * 0.0025) * 10000) / 10000.0}]
    }
    set n [llength $grid]
    set i0 0
    set best Inf
    for {set i 0} {$i < $n} {incr i} {
        set d [expr {abs([lindex $grid $i] - $Lu)}]
        if {$d < $best} { set best $d; set i0 $i }
    }
    set order [list $i0]
    for {set d 1} {$d < $n} {incr d} {
        if {$i0 - $d >= 0} { lappend order [expr {$i0 - $d}] }
        if {$i0 + $d < $n} { lappend order [expr {$i0 + $d}] }
    }
    foreach i $order {
        set L [lindex $grid $i]
        set a [okl::oklch $L $Cu $h]
        set ah [okl::oklch [expr {$L + $dH}] $Cu $h]
        set ap [okl::oklch [expr {$L + $dP}] $Cu $h]
        if {[okl::cr $a $bg] < 3 || [okl::cr $a $surface] < 3
                || [okl::cr $ah $bg] < 3 || [okl::cr $ap $bg] < 3} {
            continue
        }
        foreach fg [list $white $ink] {
            if {[okl::cr $fg $a] < $fgmin || [okl::cr $fg $ah] < $fgmin
                    || [okl::cr $fg $ap] < $fgmin} {
                continue
            }
            # The ring.  With a gap and no HC: the lightest that passes.
            # Else from L outward: darker first in light, lighter first
            # in dark.
            set vs [list $bg $surface $raised]
            if {!$gap} { lappend vs $a $ah }
            set rmin [expr {$hc ? 7.0 : 3.0}]
            set ring {}
            for {set d 1} {$d < $n && $ring eq {}} {incr d} {
                if {$gap && !$hc} {
                    set js {}
                    for {set j [expr {$n - 1}]} {$j >= 0} {incr j -1} { lappend js $j }
                    set d $n
                } else {
                    set js [expr {$dark ? [list [expr {$i + $d}] [expr {$i - $d}]]
                                        : [list [expr {$i - $d}] [expr {$i + $d}]]}]
                }
                foreach j $js {
                    if {$j < 0 || $j >= $n} { continue }
                    set r [okl::oklch [lindex $grid $j] $Cu $h]
                    set ok 1
                    foreach v $vs {
                        if {[okl::cr $r $v] < $rmin} { set ok 0; break }
                    }
                    if {$ok && $hc && [okl::cr $r $a] < 1.5} { set ok 0 }
                    if {$ok} { set ring $r; break }
                }
            }
            if {$ring eq {}} { continue }
            if {$hc} {
                set sel $a
                set sfg $fg
            } else {
                set Cs [expr {min($Cu, 0.05)}]
                set Ls [expr {$dark ? 0.34 : 0.88}]
                set sel {}
                while {$Ls > 0.05 && $Ls < 0.99} {
                    set s [okl::oklch $Ls $Cs $h]
                    if {[okl::cr $basefg $s] >= 7} { set sel $s; break }
                    set Ls [okl::step $Ls [expr {$dark ? 0.0025 : -0.0025}]]
                }
                set sfg $basefg
            }
            return [dict create accent $a accenthover $ah accentpressed $ap \
                    accentfg $fg ring $ring selectbg $sel selectfg $sfg]
        }
    }
    return -code error "no lightness of $rgb passes the rules of $scheme"
}


# ttk::theme::modern::Colors --
#	The dict of the colors in use: the set of the scheme and the
#	contrast, with the accent colors of the desktop when it gives one.

proc ttk::theme::modern::Colors {} {
    variable palette
    variable scheme
    variable contrast
    variable accent
    variable accentCache
    set set [expr {$contrast ? "hc-$scheme" : $scheme}]
    set colors [dict get $palette $set]
    if {$accent ne ""} {
	if {![info exists accentCache($accent,$set)]} {
	    if {[catch {accentPalette $accent $set} accentCache($accent,$set)]} {
		set accentCache($accent,$set) {}
	    }
	}
	set colors [dict merge $colors $accentCache($accent,$set)]
    }
    return $colors
}

# ttk::theme::modern::color NAME --
#	The color NAME of the colors in use.

proc ttk::theme::modern::color {name} {
    return [dict get [Colors] $name]
}

# ttk::theme::modern::Settings --
#	The styles of the theme, with the colors of the current scheme.

proc ttk::theme::modern::Settings {} {
    variable contrast
    variable fieldPadding
    array set c [Colors]

    # The cues of the high contrast set that are not color: a bold label
    # on the selected tab, and an edge of 2 pixels on a pressed button.
    # A disabled control has the same edge as an enabled one, in the
    # disabled colors.
    if {"ModernBoldFont" ni [font names]} {
	font create ModernBoldFont
    }
    # The bold font of a selected tab or segment: the spec of
    # TkDefaultFont, so that it has the same size and baseline.
    font configure ModernBoldFont {*}[font configure TkDefaultFont] \
	    -weight bold
    set pressedWidth [expr {$contrast ? 2 : 1}]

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
	    -selectbackground $c(selectbg) \
	    -selectforeground $c(selectfg) \
	    -focuscolor $c(ring) \
	    -ringwidth $c(ringwidth) \
	    -ringgap $c(ringoffset) \
	    -focusthickness 0 \
	    -radius 6 \
	    -ringcolor {} \
	    -surroundcolor $c(bg) \
	    -font TkDefaultFont
	ttk::style map . \
	    -foreground [list disabled $c(disabledfg)] \
	    -selectbackground [list !focus $c(selectbg)] \
	    -selectforeground [list !focus $c(selectfg)]

	# The focus ring shows only when a key moved the focus: the state
	# user1 (see FocusVisible below).
	set ring [list {focus user1} $c(ring)]

	ttk::style configure TButton \
	    -anchor center -width -9 -padding {12 4} \
	    -background $c(field) -relief flat
	ttk::style map TButton \
	    -background [list disabled $c(bg) pressed $c(accent)] \
	    -foreground [list disabled $c(disabledfg) pressed $c(accentfg)] \
	    -bordercolor [list disabled $c(disabledfg) pressed $c(accent) \
		    active $c(accent)] \
	    -borderwidth [list pressed $pressedWidth] \
	    -ringcolor [list disabled {} {*}$ring]
	ttk::style configure Accent.TButton \
	    -background $c(accent) -foreground $c(accentfg) \
	    -bordercolor $c(accent)
	ttk::style map Accent.TButton \
	    -background [list pressed $c(accenthover) active $c(accenthover)] \
	    -bordercolor [list pressed $c(accenthover) active $c(accenthover)]

	# Toolbutton.border: a check or radio button of this style is a
	# segment of a segmented control (see ttkWaylandTheme.c).  The
	# selected segment has a bold label in the high contrast set.
	ttk::style configure Toolbutton -padding {8 4} -background $c(bg) \
	    -fieldbackground $c(field) -bordercolor $c(border) \
	    -fillcolor {}
	ttk::style map Toolbutton \
	    -fillcolor [list pressed $c(accent) selected $c(accent) \
		    active $c(hover)] \
	    -foreground [list disabled $c(disabledfg) pressed $c(accentfg) \
		    selected $c(accentfg)] \
	    -font [list selected [expr {$contrast ? "ModernBoldFont" : "TkDefaultFont"}]] \
	    -ringcolor $ring

	ttk::style configure TMenubutton -padding {12 4} \
	    -background $c(field) -arrowcolor $c(muted)
	ttk::style map TMenubutton \
	    -bordercolor [list active $c(accent)] \
	    -ringcolor $ring

	foreach style {TEntry TCombobox TSpinbox} {
	    ttk::style configure $style -padding [list $fieldPadding 4] \
		-arrowcolor $c(muted) -background $c(bg) \
		-bordercolor $c(borderstrong)
	    ttk::style map $style \
		-bordercolor [list disabled $c(disabledfg) invalid $c(danger) \
			active $c(accent)] \
		-fieldbackground [list readonly $c(field) disabled $c(bg)] \
		-ringcolor [list disabled {} invalid $c(danger) focus $c(ring)]
	}
	ttk::style configure ComboboxPopdownFrame -relief flat \
	    -bordercolor $c(border)

	foreach style {TCheckbutton TRadiobutton} {
	    ttk::style configure $style -padding 2 \
		-indicatorbackground $c(field) -indicatorcolor $c(accent) \
		-indicatorforeground $c(accentfg) \
		-bordercolor $c(borderstrong) \
		-indicatormargin {0 0 8 0}
	    ttk::style map $style \
		-bordercolor [list disabled $c(disabledfg) active $c(accent)] \
		-indicatorcolor [list disabled $c(disabledfg)] \
		-indicatorbackground [list disabled $c(bg)] \
		-indicatorforeground [list disabled $c(bg)] \
		-ringcolor [list disabled {} {*}$ring]
	}

	ttk::style configure TLabel -padding 2
	ttk::style configure TLabelframe -padding 8 -radius 10 \
	    -background $c(bg) -ringwidth 0 -ringgap 0
	ttk::style configure TLabelframe.Label -foreground $c(fg)
	ttk::style configure TFrame -background $c(bg)

	ttk::style configure TNotebook -padding {8 4 8 8} -tabmargins {4 0} \
	    -background $c(bg) -ringwidth 0 -ringgap 0 \
	    -bordercolor $c(borderstrong)
	ttk::style configure TNotebook.Tab -padding {12 6} \
	    -background $c(bg) -foreground $c(muted) \
	    -bordercolor $c(bg) -lightcolor $c(bg) -darkcolor $c(bg)
	ttk::style map TNotebook.Tab \
	    -foreground [list selected $c(fg) active $c(fg) \
		    disabled $c(disabledfg)] \
	    -font [list selected [expr {$contrast ? "ModernBoldFont" : "TkDefaultFont"}]] \
	    -underlinecolor [list selected $c(accent)] \
	    -background [list selected $c(bg)]

	# The scroll bars of the theme: a thin thumb with round ends, no
	# arrows, and a trough that shows on hover.
	ttk::style configure TScrollbar -width 10 -height 10 -arrowsize 10 \
	    -background $c(thumb) -inset 2 -bordercolor {} \
	    -troughcolor $c(bg) -troughsurround $c(bg)
	ttk::style map TScrollbar \
	    -background [list pressed $c(thumbhover) active $c(thumbhover)] \
	    -troughcolor [list hover $c(track)]
	ttk::style configure TScale -slidercolor $c(knob) \
	    -sliderbordercolor $c(borderstrong) -troughcolor $c(borderstrong) \
	    -troughthickness 4 -sliderlength 16 -sliderthickness 16
	ttk::style map TScale -sliderbordercolor [list active $c(accent)]

	# The fill of a progress bar: the first accent color with a
	# contrast of 3:1 on the trough.
	set fill $c(accent)
	foreach k {accent accenthover accentpressed} {
	    if {[okl::cr $c($k) $c(track)] >= 3.0} {
		set fill $c($k)
		break
	    }
	}
	ttk::style configure TProgressbar -background $fill \
	    -troughsurround $c(bg) -bordercolor {} \
	    -troughcolor $c(track) -thickness 8 -troughthickness 8 \
	    -troughbordercolor [expr {$contrast ? $c(borderstrong) : ""}]

	ttk::style configure Treeview -background $c(field) \
	    -fieldbackground $c(field) -foreground $c(fg)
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

# ttk::theme::modern::Layouts --
#	The layouts of the theme.  They do not depend on the colors, so they
#	are made once: a new layout at each change of the colors would keep
#	the old one.

proc ttk::theme::modern::Layouts {} {
    ttk::style theme settings modern {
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
	# A check or a radio button has no dotted focus box: the indicator
	# draws the focus ring.  Switch.TCheckbutton draws a switch.
	foreach {style indicator} {
	    TCheckbutton Checkbutton.indicator
	    TRadiobutton Radiobutton.indicator
	    Switch.TCheckbutton Switch.indicator
	} {
	    ttk::style layout $style [list \
		Checkbutton.padding -sticky nswe -children [list \
		    $indicator -side left -sticky {} \
		    Checkbutton.label -side left -sticky nswe]]
	}
	ttk::style layout Toolbutton {
	    Toolbutton.border -sticky nswe -children {
		Toolbutton.padding -sticky nswe -children {
		    Toolbutton.label -sticky nswe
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
#	Add the bindings of FocusVisible to the class bindings of the ttk
#	widgets that take the focus, once.  A binding of a script on the
#	tag "all" or on a widget does not remove them.

proc ttk::theme::modern::BindFocus {} {
    foreach class {TButton TCheckbutton TRadiobutton TMenubutton TEntry
	    TCombobox TSpinbox TScale TNotebook Treeview Toolbutton
	    Toggleswitch} {
	foreach {event on} {<<TraverseIn>> 1 <FocusOut> 0 <ButtonPress> 0
		<ButtonPress-1> 0} {
	    # A class binding of <ButtonPress-1> hides the one of
	    # <ButtonPress> for the first button: add to it when it exists.
	    if {$event eq "<ButtonPress-1>" && [bind $class $event] eq ""} {
		continue
	    }
	    if {![string match *FocusVisible* [bind $class $event]]} {
		bind $class $event \
			[list +ttk::theme::modern::FocusVisible %W $on]
	    }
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
    variable contrast
    variable fieldPadding
    KeepValues
    array set c [Colors]
    foreach {pattern value} [list \
	    *background $c(bg) \
	    *foreground $c(fg) \
	    *activeBackground $c(hover) \
	    *activeForeground $c(fg) \
	    *disabledForeground $c(disabledfg) \
	    *highlightBackground $c(bg) \
	    *highlightColor $c(ring) \
	    *selectBackground $c(selectbg) \
	    *selectForeground $c(selectfg) \
	    *insertBackground $c(fg) \
	    *troughColor $c(track) \
	    *selectColor $c(field) \
	    *readonlyBackground $c(bg) \
	    *disabledBackground $c(bg) \
	    *buttonBackground $c(field) \
	    *Entry.background $c(field) \
	    *Spinbox.background $c(field) \
	    *Listbox.background $c(field) \
	    *Listbox.selectBackground $c(accent) \
	    *Listbox.selectForeground $c(accentfg) \
	    *Listbox.activeStyle underline \
	    *Text.background $c(field) \
	    *Canvas.background $c(field) \
	    *Button.background $c(field) \
	    *Menubutton.background $c(field) \
	    *Menu.background $c(field) \
	    *Menu.activeBackground $c(accent) \
	    *Menu.activeForeground $c(accentfg) \
	    *modernLook 1 \
	    *Labelframe.padX 10 \
	    *Labelframe.padY 6 \
	    *Text.padX 10 \
	    *Text.padY 6 \
	    *fieldInset [expr {$fieldPadding + 1 + $c(ringwidth)
		    + $c(ringoffset)}] \
	    *surroundColor $c(bg) \
	    *borderColor $c(border) \
	    *controlBorderColor $c(borderstrong) \
	    *highContrast $contrast \
	    *accentColor $c(accent) \
	    *accentForeground $c(accentfg) \
	    *ringColor $c(ring) \
	    *hoverColor $c(hover) \
	    *fieldColor $c(field) \
	    *chevronColor $c(muted) \
	    *thumbColor $c(thumb) \
	    *thumbHoverColor $c(thumbhover) \
	    *trackColor $c(track) \
	    *knobColor $c(knob) \
	    *Canvas.foreground $c(fg) \
	    *Menu.selectColor $c(fg) \
	    *Scrollbar.background $c(thumb) \
	    *Scrollbar.activeBackground $c(thumbhover) \
	    *Scale.troughColor $c(borderstrong) \
	    *Scale.activeBackground $c(accent)] {
	AddOption $pattern $value
    }
}

# ttk::theme::modern::ClassOptions --
#	The color options of each class of classic widget, and their
#	defaults: a dict class -> {name default ...}, made once from a
#	widget of each class.  Toplevel has the options of Frame.

proc ttk::theme::modern::ClassOptions {} {
    variable classOptions
    if {[info exists classOptions]} {
	return $classOptions
    }
    set classOptions {}
    foreach {class cmd} {Button button Checkbutton checkbutton
	    Radiobutton radiobutton Label label Labelframe labelframe
	    Frame frame Entry entry Spinbox spinbox Listbox listbox Text text
	    Canvas canvas Menubutton menubutton Menu menu Scrollbar scrollbar
	    Scale scale Message message Panedwindow panedwindow} {
	set w .__modernProbe$class
	if {[catch {$cmd $w} msg]} {
	    continue
	}
	set opts {}
	foreach spec [$w configure] {
	    if {[llength $spec] == 5} {
		lassign $spec opt name dbclass dflt
		dict set opts $name $dflt
	    }
	}
	destroy $w
	dict set classOptions $class $opts
    }
    dict set classOptions Toplevel [dict get $classOptions Frame]
    return $classOptions
}

# ttk::theme::modern::AddOption PATTERN VALUE --
#	Add PATTERN to the option database at the priority widgetDefault.
#	A pattern "*name" of an option of the classic widgets becomes one
#	key "*Class.name" for each class that has the option, so that
#	RemoveOptions can give each class its own default again.  The keys
#	go into the variable added.

proc ttk::theme::modern::AddOption {pattern value} {
    variable added
    variable current
    set keys [list $pattern]
    if {[regexp {^\*([a-z][A-Za-z]*)$} $pattern -> name]} {
	set keys {}
	dict for {class opts} [ClassOptions] {
	    if {[dict exists $opts $name]} {
		lappend keys *$class.$name
	    }
	}
	if {![llength $keys]} {
	    set keys [list $pattern]
	}
    }
    foreach key $keys {
	set added($key) 1
	set current($key) $value
	option add $key $value widgetDefault
    }
}

# ttk::theme::modern::KeepValues --
#	Keep the values that the keys of Classic have before a change, in
#	the array before, so that Retint knows which values of a widget came
#	from the theme.

proc ttk::theme::modern::KeepValues {} {
    variable current
    variable before
    array unset before
    array set before [array get current]
}

# ttk::theme::modern::RemoveOptions --
#	Give the keys that Classic added their defaults again: the default
#	of the class for an option of a widget, and 0 for modernLook and
#	highContrast, which turn the drawing of the modern look off.

proc ttk::theme::modern::RemoveOptions {} {
    variable added
    variable current
    KeepValues
    set classOptions [ClassOptions]
    foreach key [array names added] {
	if {[regexp {^\*([A-Z][A-Za-z]*)\.([a-z][A-Za-z]*)$} $key -> class name]
		&& [dict exists $classOptions $class $name]} {
	    set current($key) [dict get $classOptions $class $name]
	    option add $key $current($key) widgetDefault
	} elseif {[string match *modernLook $key]
		|| [string match *highContrast $key]} {
	    option add $key 0 widgetDefault
	}
    }
}

# ttk::theme::modern::ThemeChanged --
#	Runs before ::ttk::ThemeChanged, when [ttk::style theme use] sets a
#	theme.  The classic widgets take the colors of the theme only while
#	the theme in use is modern.

proc ttk::theme::modern::ThemeChanged {args} {
    variable inUse
    set now [expr {[ttk::style theme use] eq "modern"}]
    if {[info exists inUse] && $now == $inUse} {
	return
    }
    set inUse $now
    if {$now} {
	Classic
    } else {
	RemoveOptions
    }
    if {[winfo exists .]} {
	Retint .
    }
}

# ttk::theme::modern::Appearance --
#	Read the appearance settings of the desktop into the variables
#	scheme, contrast, accent, and reducedMotion.  On Wayland they come
#	from the settings portal (::tk::wayland::appearance): color-scheme 1
#	is dark, contrast 1 is more contrast, accent-color is an RGB color,
#	and reduced-motion 1 asks for less motion.  These variables of the
#	environment win: TK_COLOR_SCHEME (dark or light), TK_CONTRAST (high
#	or normal), TK_ACCENT_COLOR (a color, or none), and
#	TK_REDUCED_MOTION (1 or 0).

proc ttk::theme::modern::Appearance {} {
    global env
    variable scheme
    variable contrast
    variable accent
    variable reducedMotion
    set d {}
    if {[llength [info commands ::tk::wayland::appearance]]} {
	catch {set d [::tk::wayland::appearance]}
	catch {::tk::wayland::appearance watch ::ttk::theme::modern::SettingChanged}
    }
    set scheme [expr {[dict getdef $d color-scheme 0] == 1 ? "dark" : "light"}]
    set contrast [expr {[dict getdef $d contrast 0] == 1}]
    set reducedMotion [expr {[dict getdef $d reduced-motion 0] == 1}]
    set accent [RgbColor [dict getdef $d accent-color {}]]
    if {[info exists env(TK_COLOR_SCHEME)]
	    && $env(TK_COLOR_SCHEME) in {dark light}} {
	set scheme $env(TK_COLOR_SCHEME)
    }
    if {[info exists env(TK_CONTRAST)] && $env(TK_CONTRAST) in {high normal}} {
	set contrast [expr {$env(TK_CONTRAST) eq "high"}]
    }
    if {[info exists env(TK_ACCENT_COLOR)]} {
	set accent [NormalColor $env(TK_ACCENT_COLOR)]
    }
    if {[info exists env(TK_REDUCED_MOTION)]
	    && [string is boolean -strict $env(TK_REDUCED_MOTION)]} {
	set reducedMotion [expr {!!$env(TK_REDUCED_MOTION)}]
    }
}

# ttk::theme::modern::SettingChanged KEY VALUE --
#	The desktop changed the setting KEY of org.freedesktop.appearance.
#	Follow it, unless a variable of the environment fixes that setting,
#	and give the widgets the new colors.

proc ttk::theme::modern::SettingChanged {key value} {
    global env
    variable scheme
    variable contrast
    variable accent
    variable reducedMotion
    switch -- $key {
	color-scheme {
	    if {[info exists env(TK_COLOR_SCHEME)]} {
		return
	    }
	    set scheme [expr {$value == 1 ? "dark" : "light"}]
	}
	contrast {
	    if {[info exists env(TK_CONTRAST)]} {
		return
	    }
	    set contrast [expr {$value == 1}]
	}
	accent-color {
	    if {[info exists env(TK_ACCENT_COLOR)]} {
		return
	    }
	    set accent [RgbColor $value]
	}
	reduced-motion {
	    if {![info exists env(TK_REDUCED_MOTION)]} {
		set reducedMotion [expr {$value == 1}]
	    }
	    return
	}
	default {
	    return
	}
    }
    Apply
}

# ttk::theme::modern::RgbColor RGB --
#	The accent color of the portal (three numbers from 0 to 1) as
#	"#rrggbb", or {} for a value out of that range.

proc ttk::theme::modern::RgbColor {rgb} {
    if {[llength $rgb] != 3 || [::tcl::mathfunc::min {*}$rgb] < 0
	    || [::tcl::mathfunc::max {*}$rgb] > 1} {
	return {}
    }
    lassign $rgb r g b
    return [format #%02x%02x%02x [expr {round($r * 255)}] \
	    [expr {round($g * 255)}] [expr {round($b * 255)}]]
}

# ttk::theme::modern::NormalColor COLOR --
#	COLOR as "#rrggbb", or {} for {} and "none".  Gives an error for a
#	name that is not a color.

proc ttk::theme::modern::NormalColor {color} {
    if {$color in {"" none}} {
	return {}
    }
    lassign [winfo rgb . $color] r g b
    return [format #%02x%02x%02x [expr {$r >> 8}] [expr {$g >> 8}] \
	    [expr {$b >> 8}]]
}

# ttk::theme::modern::setScheme SCHEME --
#	Use the colors of SCHEME ("light" or "dark").  The ttk widgets
#	change at once.  The option database changes for classic widgets
#	that come later.

proc ttk::theme::modern::setScheme {name} {
    variable scheme
    if {$name ni {light dark}} {
	return -code error -errorcode [list TK LOOKUP SCHEME $name] \
		"bad scheme \"$name\": must be dark or light"
    }
    set scheme $name
    Apply
    return $scheme
}

# ttk::theme::modern::setContrast ?CONTRAST? --
#	With no argument, the contrast in use: "high" or "normal".  With
#	one, use that contrast.

proc ttk::theme::modern::setContrast {args} {
    variable contrast
    if {[llength $args] > 1} {
	return -code error -errorcode {TCL WRONGARGS} "wrong # args: should\
		be \"ttk::theme::modern::setContrast ?contrast?\""
    }
    if {[llength $args] == 1} {
	set name [lindex $args 0]
	if {$name ni {high normal}} {
	    return -code error -errorcode [list TK LOOKUP CONTRAST $name] \
		    "bad contrast \"$name\": must be high or normal"
	}
	set contrast [expr {$name eq "high"}]
	Apply
    }
    return [expr {$contrast ? "high" : "normal"}]
}

# ttk::theme::modern::setAccent ?COLOR? --
#	With no argument, the accent color of the desktop in use, or {}
#	for the accent of the palette.  With one, use that color: the
#	accent colors of each set come from accentPalette.  {} or "none"
#	gives the accent of the palette again.

proc ttk::theme::modern::setAccent {args} {
    variable accent
    if {[llength $args] > 1} {
	return -code error -errorcode {TCL WRONGARGS} "wrong # args: should\
		be \"ttk::theme::modern::setAccent ?color?\""
    }
    if {[llength $args] == 1} {
	set accent [NormalColor [lindex $args 0]]
	Apply
    }
    return $accent
}

# ttk::theme::modern::Apply --
#	Give the ttk styles, the option database, and the classic widgets
#	the colors in use.

proc ttk::theme::modern::Apply {} {
    variable inUse
    Settings
    if {[info exists inUse] && $inUse} {
	Classic
	Retint .
    }
}

# ttk::theme::modern::Retint W --
#	Give W and the classic widgets in it the colors of the option
#	database, for each color option that still has its value of the
#	option database or of the widget.  Each option that a script set
#	stays.  The ttk widgets take the colors from their styles.

proc ttk::theme::modern::Retint {w} {
    variable last
    variable before
    variable current
    if {$w eq "."} {
	# Forget the values of the widgets that are gone.
	foreach key [array names last] {
	    if {![winfo exists [lindex [split $key ,] 0]]} {
		unset last($key)
	    }
	}
    }
    if {[catch {$w instate !disabled}] && ![catch {$w configure} specs]} {
	foreach spec $specs {
	    if {[llength $spec] != 5} {
		continue
	    }
	    lassign $spec opt name class dflt value
	    if {![regexp {olor|Background$|Foreground$} $class]} {
		continue
	    }
	    set new [option get $w $name $class]
	    if {$new eq "" && $w eq "."
		    && [info exists current(*Toplevel.$name)]} {
		# The class of the main window is the name of the
		# application, so the keys *Toplevel.* miss it.
		set new $current(*Toplevel.$name)
	    }
	    if {$new eq ""} {
		continue
	    }
	    set key *[winfo class $w].$name
	    if {$value eq $dflt || ([info exists last($w,$opt)]
		    && $value eq $last($w,$opt))
		    || ([info exists before($key)] && $value eq $before($key))} {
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
	return -code error -errorcode {TCL WRONGARGS} \
		"wrong # args: should be \"tk::colorscheme ?scheme?\""
    }
    if {[llength $args] == 1} {
	return [ttk::theme::modern::setScheme [lindex $args 0]]
    }
    return $::ttk::theme::modern::scheme
}

ttk::theme::modern::Appearance
ttk::theme::modern::Layouts
ttk::theme::modern::Settings

# Modern is the default theme on Wayland, so the classic widgets take its
# colors from the start.  [ttk::style theme use] calls ::ttk::ThemeChanged
# at idle time; another theme then gives them their defaults again.
ttk::theme::modern::Classic
set ttk::theme::modern::inUse 1
if {[winfo exists .]} {
    ttk::theme::modern::Retint .
}
trace add execution ::ttk::ThemeChanged enter ttk::theme::modern::ThemeChanged
