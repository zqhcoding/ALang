#!al
function F() {
  return
}
assert(F() == void)
<: "PASS: empty return\n"
