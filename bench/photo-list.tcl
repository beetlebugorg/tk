# A photo put of data that is already a list (MatchStringFormat). Each
# case prints "NAME MICROSECONDS" for 10 puts of 512x512 pixels. The
# "string" case has the same data with no list form: a control.
wm withdraw .
image create photo p -width 512 -height 512
proc case {name script} {
    set t [clock microseconds]
    for {set i 0} {$i < 10} {incr i} { uplevel #0 $script }
    puts "$name [expr {[clock microseconds] - $t}]"
}
set row [lrepeat 512 #336699]
set rows [lrepeat 512 $row]
llength $rows
case list-512 {p put $rows}
set small [lrepeat 64 [lrepeat 64 #336699]]
llength $small
case list-64 {for {set j 0} {$j < 64} {incr j} {p put $small}}
case string-512 {p put [string range "$rows " 0 end-1]}
exit
