#!al
x = 0
if true {
  x = 1
} else {
  x = 2
}
assert(x == 1)
if false {
  x = 3
} else {
  x = 4
}
assert(x == 4)
<: "PASS: §5.1.2 if-else\n"
