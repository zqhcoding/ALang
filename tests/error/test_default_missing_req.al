#!al
# Test: missing required argument (param after default is omitted)
function F(a, b=10, c) { return a + b + c }
F(1)
