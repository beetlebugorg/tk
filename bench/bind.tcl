# The delete of objects that have their own bindings (Tk_DeleteAllBindings).
# Each case prints "NAME MICROSECONDS". The "tag" cases bind one canvas
# tag for all items: a control, since those items have no binding of
# their own.
wm withdraw .
canvas .c
proc case {name script} {
    set t [clock microseconds]
    uplevel #0 $script
    puts "$name [expr {[clock microseconds] - $t}]"
}
foreach n {2000 10000} {
    for {set i 0} {$i < $n} {incr i} {
        .c bind [.c create rectangle $i 0 [expr {$i + 5}] 5] <Enter> {set x 1}
    }
    case canvas-bound-$n {.c delete all}
    for {set i 0} {$i < $n} {incr i} {
        .c create rectangle $i 0 [expr {$i + 5}] 5 -tags r
    }
    .c bind r <Enter> {set x 1}
    case canvas-tag-$n {.c delete all}
    .c bind r <Enter> {}
}
text .t
for {set i 0} {$i < 5000} {incr i} {
    .t tag bind link$i <Button-1> {set x 1}
}
case text-tags-5000 {.t tag delete {*}[.t tag names]}
exit
