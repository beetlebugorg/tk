# A photo put of data with color names (ParseColorAsStandard). Each case
# prints "NAME MICROSECONDS" for one put of 200x100 pixels. The "hex" case
# has the same data as hex colors, which need no X request: a control.
wm withdraw .
image create photo p -width 200 -height 100
proc case {name script} {
    set t [clock microseconds]
    uplevel #0 $script
    puts "$name [expr {[clock microseconds] - $t}]"
}
set names {red green blue yellow cyan magenta orange purple gray50 navy}
set row {}
for {set i 0} {$i < 200} {incr i} {
    lappend row [lindex $names [expr {$i % 10}]]
}
set rows [lrepeat 100 $row]
set hex [lmap c $row {format #%02x%02x%02x [expr {[string length $c] * 20}] 0 0}]
set hexrows [lrepeat 100 $hex]
set alpharows [lrepeat 100 [lmap c $row {string cat $c @0.5}]]
case names-20000 {p put $rows}
case names-alpha-20000 {p put $alpharows}
case hex-20000 {p put $hexrows}
exit
