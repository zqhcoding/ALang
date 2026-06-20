#!al
arr = [1, 2, 3]
sum = 0
for x : arr {
  sum = sum + x
}
assert(sum == 6)
rev = []
for x : ~arr {
  rev.append(x)
}
assert(rev[0] == 3 && rev[2] == 1)
<: "PASS: §5.2.2 for-in loop\n"
