#!al

# §8.3.5: Break in iteration

arr = [1, 2, 3, 4, 5]
result = []
for x : arr {
  if x > 3 { break }
  result.push(x)
}
assert(result.len == 3)
assert(result[0] == 1)
assert(result[1] == 2)
assert(result[2] == 3)
<: "PASS: §8.3.5 iteration break\n"
