#!al

# SPEC 9.3.6: Continue/skip in iteration

lst = [1, 2, 3, 4, 5]
result = []
for x : lst {
  if x % 2 == 0 { continue }
  result.push(x)
}
assert(result.len == 3)
assert(result[0] == 1)
assert(result[1] == 3)
assert(result[2] == 5)
<: "PASS: §9.3.6 iteration skip\n"
