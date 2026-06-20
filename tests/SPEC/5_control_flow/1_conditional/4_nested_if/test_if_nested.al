#!al
x = 0
y = 0
if true {
  if true {
    x = 1
    y = 2
  }
}
assert(x == 1 && y == 2)
<: "PASS: §5.1.4 nested if\n"
