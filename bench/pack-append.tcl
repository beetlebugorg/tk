# The pack of many windows into one container (ConfigureContent). Each
# case prints "NAME MICROSECONDS". The "pack" cases create and pack N
# frames. The "create" case only creates 20000 frames: a control.
wm withdraw .
proc case {name script} {
    set t [clock microseconds]
    uplevel #0 $script
    puts "$name [expr {[clock microseconds] - $t}]"
}
foreach n {5000 20000} {
    frame .f
    for {set i 0} {$i < $n} {incr i} {frame .f.w$i}
    case pack-$n {for {set i 0} {$i < $n} {incr i} {pack .f.w$i}}
    destroy .f
}
frame .f
case create-20000 {for {set i 0} {$i < 20000} {incr i} {frame .f.w$i}}
destroy .f
exit
