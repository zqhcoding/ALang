#!al
# SPEC §5.2.3: numeric range loop (for i : range(...))

# range(n): 0, 1, ..., n-1
s = 0
for i : range(5) {
  s = s + i
}
assert(s == 10)

# range(s, e): s, s+1, ..., e-1
seen = []
for i : range(2, 6) {
  seen.append(i)
}
assert(seen.len == 4 && seen[0] == 2 && seen[3] == 5)

# range(s, e, step): custom step
steps = []
for i : range(0, 10, 2) {
  steps.append(i)
}
assert(steps.len == 5)
assert(steps[0] == 0 && steps[1] == 2 && steps[2] == 4 && steps[3] == 6 && steps[4] == 8)

# negative step iterates in reverse (stop exclusive)
down = []
for i : range(5, 0, -1) {
  down.append(i)
}
assert(down.len == 5)
assert(down[0] == 5 && down[1] == 4 && down[2] == 3 && down[3] == 2 && down[4] == 1)

# range returns a list (SPEC 15.2), so it can be stored first then iterated
nums = range(0, 5)
assert(nums.len == 5)
total = 0
for i : nums {
  total = total + i
}
assert(total == 10)

# replaces the hand-written while counting loop
n = 4
acc = 0
for i : range(n) {
  acc = acc + i * 2
}
assert(acc == 12)

<: "PASS: §5.2.3 numeric range loop"
