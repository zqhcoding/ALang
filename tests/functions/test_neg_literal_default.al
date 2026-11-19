#!al
# Pin: a negative literal default (step = -1) is rejected at compile time --
# the '-' is parsed as an operator, and only bare literals are legal defaults
# See the matching section in the stage report.

function F(step = -1) {
    return step
}
print("unreachable")
