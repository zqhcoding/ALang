#!al
i = 0
while true {
  i = i + 1
  if i >= 3 {
    break
  }
}
assert(i == 3)
arr = []
for x : [1, 2, 3] {
  if x == 2 {
    break
  }
  arr.append(x)
}
assert(arr.len == 1)
<: "PASS: §5.3.1 break\n"
