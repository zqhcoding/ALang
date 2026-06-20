#!al

# §8.2.4: Reverse traversal

arr = [1, 2, 3, 4, 5]
i = arr.len - 1
result = []
while i >= 0 {
  result.push(arr[i])
  i = i - 1
}
assert(result.len == 5)
assert(result[0] == 5)
assert(result[1] == 4)
assert(result[2] == 3)
assert(result[3] == 2)
assert(result[4] == 1)
<: "PASS: §8.2.4 reverse loop\n"
