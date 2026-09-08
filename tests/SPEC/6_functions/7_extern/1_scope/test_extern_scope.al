#!al
# SPEC §6.7.1: without extern, write creates a new local variable
function Outer() {
  msg = "outer"
  function Inner() {
    return msg
  }
  function Writer() {
    extern msg
    msg = "changed"
  }
  Writer()
  return Inner()
}
assert(Outer() == "changed")
<: "PASS: §6.7.1 extern scope rules\n"
