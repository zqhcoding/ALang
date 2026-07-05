#!al
function Find(arr, target) {
  i = 0
  while i < arr.len {
    if arr[i] == target {
      return i
    }
    i = i + 1
  }
  return -1
}
assert(Find([10, 20, 30], 20) == 1)
assert(Find([10, 20, 30], 99) == -1)
<: "PASS: §5.4.5 return in loop\n"
