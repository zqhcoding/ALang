#!al
# SPEC 6.7: extern on a name that resolves to neither a parent-function local
# nor a module global creates a module-level global on first assignment.
function Make() {
    extern fresh_name
    fresh_name = 7
    return fresh_name
}
assert(Make() == 7, "Make returns the global")
assert(fresh_name == 7, "extern-created name is a module global: " + str(fresh_name))

# a second function sees the same module global through extern
function Bump() {
    extern fresh_name
    fresh_name = fresh_name + 1
}
Bump()
assert(fresh_name == 8, "module global shared across functions: " + str(fresh_name))
<: "PASS: 6.7 extern on unknown name creates a module global"
