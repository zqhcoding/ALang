#!al
function F(x = 10) {
  return x
}
assert(F() == 10)
assert(F(5) == 5)
<: "PASS: §6.2.1 default parameter\n"

# §6.2.1: scientific-notation float literal as default value (single token,
# no unary-minus operator involved).
function G(eps = 1e-6) {
  return eps * 1000000
}
assert(G() == 1.0)
assert(G(2e-3) == 2000.0)
<: "PASS: §6.2.1 scientific-notation default value\n"
