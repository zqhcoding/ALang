#!al
function ProcessInt(n) {
  return n * 10
}
function ProcessFloat(f) {
  return f + 0.5
}
function ProcessStr(s) {
  return s + "!"
}
assert(ProcessInt(5) == 50)
assert(ProcessFloat(2.5) == 3.0)
assert(ProcessStr("hi") == "hi!")
<: "PASS: §6.2.3 param type inference\n"
