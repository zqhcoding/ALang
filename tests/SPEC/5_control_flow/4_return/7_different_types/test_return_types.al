#!al
function f(x) {
  if x == 0 { return 42 }
  elif x == 1 { return "hi" }
  else { return true }
}
assert(f(0) == 42)
assert(f(1) == "hi")
assert(f(2) == true)
<: "PASS: §5.4.7 return different types\n"
