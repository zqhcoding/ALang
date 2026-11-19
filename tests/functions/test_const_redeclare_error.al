#!al
# Negative pin: const must create a NEW binding; applying it to
# an existing variable is a compile error.
x = 1
const x = 2
