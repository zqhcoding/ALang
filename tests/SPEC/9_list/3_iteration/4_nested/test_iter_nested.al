#!al

# SPEC 9.3.4: Nested iteration over matrix

grid = [[1, 2], [3, 4]]
sum = 0
for row : grid {
  for x : row {
    sum = sum + x
  }
}
assert(sum == 10)
<: "PASS: §9.3.4 nested iteration\n"
