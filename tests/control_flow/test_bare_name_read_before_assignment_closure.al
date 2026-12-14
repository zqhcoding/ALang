#!al
# Bare-name declaration (4.8) compile error: a closure created BEFORE the
# assignment is a read of the flagged name (the closure may run before the
# assignment), so compiling the closure body is a compile error.
h
f = function() {
    return h
}
h = 1
print(f())
