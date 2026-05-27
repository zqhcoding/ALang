# Test: Set operations (union, intersection, difference) and iteration

# ===== union =====
s1 = {1, 2}
s2 = {2, 3}
s3 = s1.union(s2)
assert(s3.len == 3)
assert(s3.contains(1) == true)
assert(s3.contains(2) == true)
assert(s3.contains(3) == true)

# union with empty set
s4 = s1.union(set())
assert(s4.len == 2)

# ===== intersection =====
s5 = {1, 2, 3}
s6 = {2, 3, 4}
s7 = s5.intersection(s6)
assert(s7.len == 2)

# intersection with empty set
s8 = s5.intersection(set())
assert(s8.len == 0)

# ===== difference =====
s9 = {1, 2, 3, 4}
s10 = {2, 4}
s11 = s9.difference(s10)
assert(s11.len == 2)
assert(s11.contains(1) == true)
assert(s11.contains(3) == true)

# ===== iteration via to_list =====
s12 = {1, 2, 3}
total = 0
for m : s12.to_list() {
  total = total + 1
}
assert(total == 3)

# ===== build set in loop =====
s13 = set()
for i : [1, 2, 3, 4, 5] {
  s13.add(i)
}
assert(s13.len == 5)
assert(s13.contains(3) == true)

# ===== membership check in loop =====
s14 = {1, 2, 3, 4, 5}
count = 0
for i : [1, 3, 5, 7, 9] {
  if s14.contains(i) {
    count = count + 1
  }
}
assert(count == 3)