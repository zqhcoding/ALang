#!al
# Missing required argument reported through the keyword-argument call path:
# the caret must span the whole call expression.
function F(a, b=10, c) {
    return a + b + c
}
F(1, b=2)
