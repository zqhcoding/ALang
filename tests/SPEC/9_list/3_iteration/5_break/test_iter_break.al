#!al

# SPEC 9.3.5: Break in iteration

lst = [1, 2, 3, 4, 5]
result = []
for x : lst {
  if x > 3 { break }
  result.push(x)
}
assert(result.len == 3)
assert(result[0] == 1)
assert(result[1] == 2)
assert(result[2] == 3)
<: "PASS: §9.3.5 iteration break\n"
