# Text widths with an Xft font (Tk_MeasureChars). Each case prints
# "NAME MICROSECONDS" for 2000 measures of a string of 900 characters,
# or for the layout of a text widget. The "cjk" case has characters
# above 255 only: a control.
wm withdraw .
font create f -family Helvetica -size 12
proc case {name script} {
    set t [clock microseconds]
    uplevel #0 $script
    puts "$name [expr {[clock microseconds] - $t}]"
}
set s [string repeat "The quick brown fox jumps over the lazy dog. " 20]
set u [string repeat "中文" 450]
font measure f $s
font measure f $u
case ascii-2000 {for {set i 0} {$i < 2000} {incr i} {font measure f $s}}
case cjk-2000 {for {set i 0} {$i < 2000} {incr i} {font measure f $u}}
text .t -font f -wrap word -width 80
pack .t
for {set i 0} {$i < 5000} {incr i} {
    .t insert end "Line $i: The quick brown fox jumps over the lazy dog, and then some more words to wrap.\n"
}
case text-layout-5000 {.t count -update -ypixels 1.0 end}
exit
