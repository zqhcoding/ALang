#!al
# SPEC 8.2.1/26.2: compile warnings share the error layout with a "warning: "
# headline prefix, do not abort compilation, and leave the exit code at 0.
# The producer is the spec 6.7 extern-creates-global warning.
function Make() {
    extern fresh_name
    fresh_name = 7
    return fresh_name
}
assert(Make() == 7, "warning must not change extern creation behavior")
assert(fresh_name == 7, "module global visible after warned creation")
<: "PASS: warning keeps exit code 0 and program runs"
