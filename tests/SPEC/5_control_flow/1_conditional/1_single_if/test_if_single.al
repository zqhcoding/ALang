#!al
x = 0
if true {
  x = 1
}
assert(x == 1)
if false {
  x = 2
}
assert(x == 1)
<: "PASS: §5.1.1 single if\n"
