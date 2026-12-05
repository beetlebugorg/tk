# Character indices on a line of 1,000,000 characters (TkTextMakeCharIndex
# and TkTextIndexForwChars). Each case prints "NAME MICROSECONDS" for 200
# indices. The "latin1" cases have no ASCII character on the line, so each
# character still needs a decode: a control.
wm withdraw .
text .t
proc case {name script} {
    set t [clock microseconds]
    for {set i 0} {$i < 200} {incr i} { uplevel #0 $script }
    puts "$name [expr {[clock microseconds] - $t}]"
}
foreach {kind chars} [list ascii abcdefghij latin1 [string repeat é 10]] {
    .t delete 1.0 end
    .t insert end [string repeat $chars 100000]
    set n 500000
    case $kind-linechar {.t index 1.[incr n]}
    set n 500000
    case $kind-forwchars {.t index "1.0 + [incr n] chars"}
}
exit
