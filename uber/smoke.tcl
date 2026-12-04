# smoke.tcl: start Tk, print the versions, and stop.
set out [list [info patchlevel] [package require Tk] [tk windowingsystem]]
if {[llength $argv]} {
    set f [open [lindex $argv 0] w]
    puts $f [join $out \n]
    close $f
}
puts [join $out \n]
exit
