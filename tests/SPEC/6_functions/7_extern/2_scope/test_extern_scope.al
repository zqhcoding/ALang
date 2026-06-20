#!al
function outer() {
  msg = "outer"
  function inner() {
    return msg
  }
  function writer() {
    extern msg
    msg = "changed"
  }
  writer()
  return inner()
}
assert(outer() == "changed")
<: "PASS: §6.7.1 extern scope rules\n"
