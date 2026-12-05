# A check of the bench workflow: one case of text inserts.
wm withdraw .
text .t
set t0 [clock microseconds]
for {set i 0} {$i < 20000} {incr i} { .t insert end "line $i\n" }
puts "text-insert [expr {[clock microseconds] - $t0}]"
exit
