#!al
x = 0
if false {
  x = 1
} elif true {
  x = 2
} else {
  x = 3
}
assert(x == 2)
if false {
  x = 4
} elif false {
  x = 5
} else {
  x = 6
}
assert(x == 6)
<: "PASS: §5.1.3 if-elif-else\n"
