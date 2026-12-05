# Inserts and deletes at the top of a long listbox (MigrateHashEntries).
# Each case prints "NAME MICROSECONDS" for 2000 pairs of a delete and an
# insert. The "end" case changes only the end of the list: a control.
wm withdraw .
listbox .l
.l insert end {*}[lrepeat 20000 row]
proc case {name script} {
    set t [clock microseconds]
    for {set i 0} {$i < 2000} {incr i} { uplevel #0 $script }
    puts "$name [expr {[clock microseconds] - $t}]"
}
case front-20000 {.l delete 0; .l insert end new}
case insert-0-20000 {.l insert 0 new; .l delete end}
case end-20000 {.l delete end; .l insert end new}
exit
