#!al
arr = []
for x : [1, 2, 3, 4] {
  if x % 2 == 0 {
    continue
  }
  arr.append(x)
}
assert(arr[0] == 1 && arr[1] == 3)
<: "PASS: §5.3.2 continue\n"
