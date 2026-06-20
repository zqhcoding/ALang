#!al
function process_int(n) {
  return n * 10
}
function process_float(f) {
  return f + 0.5
}
function process_str(s) {
  return s + "!"
}
assert(process_int(5) == 50)
assert(process_float(2.5) == 3.0)
assert(process_str("hi") == "hi!")
<: "PASS: §6.2.3 param type inference\n"
