#!al
# Negative pin (spec 3.4.1): augmented assignment on a const binding is a
# compile error.
const G = 1
G += 1
