# Deletes of the widest element of a long listbox (ListboxDeleteSubCmd).
# Each case prints "NAME MICROSECONDS" for 2000 pairs of a delete end and
# an insert end. In the "wide" cases the deleted element is the widest one,
# so the max width must be found again. The "width0" case has -width 0,
# where the requested width needs the max width at once: a control.
wm withdraw .
proc case {name script} {
    set t [clock microseconds]
    for {set i 0} {$i < 2000} {incr i} { uplevel #0 $script }
    puts "$name [expr {[clock microseconds] - $t}]"
}
foreach n {5000 20000} {
    listbox .l
    .l insert end {*}[lrepeat $n a] {a wide element}
    case wide-$n {.l delete end; .l insert end {a wide element}}
    destroy .l
}
listbox .l
.l insert end {*}[lrepeat 20000 {a wide element}] a
case narrow-20000 {.l delete end; .l insert end a}
destroy .l
listbox .l -width 0
.l insert end {*}[lrepeat 20000 a] {a wide element}
case width0-20000 {.l delete end; .l insert end {a wide element}}
exit
