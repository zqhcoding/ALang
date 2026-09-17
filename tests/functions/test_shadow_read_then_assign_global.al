#!al
# SPEC 6.7: after an outer module global was READ in this scope, a bare
# assignment to the same name must not silently create a diverging local --
# it is a compile error; use extern to write the outer variable.
counter = 0
function Bump() {
    v = counter
    counter = v + 1
    return counter
}
Bump()
