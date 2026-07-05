#!al
function F(x) {
  if x == 0 { return 42 }
  elif x == 1 { return "hi" }
  else { return true }
}
assert(F(0) == 42)
assert(F(1) == "hi")
assert(F(2) == true)
<: "PASS: §5.4.7 return different types\n"
