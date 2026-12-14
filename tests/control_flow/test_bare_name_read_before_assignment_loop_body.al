#!al
# Bare-name declaration (4.8) compile error: assigned only inside the loop
# body, the flag comes back after the loop (the body may run zero times), so
# the read after the loop is a compile error.
h
i = 0
while i < 3 {
    h = i
    i = i + 1
}
print(h)
