#!al
# Bare-name declaration (4.8) compile error: a missing else branch leaves the
# maybe-unassigned flag up (the false path reaches the read unassigned), so
# the read after the if is a compile error.
h
c = true
if c {
    h = 1
}
print(h)
