# Test: Set methods (all 15)
# Covers: add, remove, pop, clear, contains/has, empty, copy,
#         union, intersection, difference, to_list, map, filter, join, to_string

# ===== add =====
s1 = {1, 2, 3}
s1.add(4)
assert(s1.len == 4)
assert(s1.contains(4) == true)

# add duplicate (no effect)
s1.add(1)
assert(s1.len == 4)

# chaining
s2 = {1}
s2.add(2).add(3).add(4)
assert(s2.len == 4)

# ===== remove =====
s3 = {1, 2, 3}
s3.remove(2)
assert(s3.len == 2)
assert(s3.contains(2) == false)

# remove non-existent (no effect)
s3.remove(99)
assert(s3.len == 2)

# ===== pop =====
s4 = {1, 2, 3}
p = s4.pop()
assert(s4.len == 2)
assert(p == 1 || p == 2 || p == 3)

# ===== clear =====
s5 = {1, 2, 3}
s5.clear()
assert(s5.len == 0)
assert(s5.empty() == true)

# ===== contains / has =====
s6 = {1, 2, 3}
assert(s6.contains(1) == true)
assert(s6.contains(99) == false)
assert(s6.has(2) == true)
assert(s6.has("2") == false)  # string "2" is different from int 2
assert(s6.has("missing") == false)

# ===== empty =====
s7 = set()
assert(s7.empty() == true)

s8 = {1}
assert(s8.empty() == false)

# ===== copy =====
s9 = {1, 2, 3}
s10 = s9.copy()
assert(s10.len == 3)
s10.add(4)
assert(s9.len == 3)  # original unchanged

# ===== union =====
s11 = {1, 2, 3}
s12 = {3, 4, 5}
s13 = s11.union(s12)
assert(s13.len == 5)
assert(s13.contains(1) == true)
assert(s13.contains(4) == true)

# ===== intersection =====
s14 = {1, 2, 3}
s15 = {2, 3, 4}
s16 = s14.intersection(s15)
assert(s16.len == 2)
assert(s16.contains(2) == true)
assert(s16.contains(3) == true)

# ===== difference =====
s17 = {1, 2, 3}
s18 = {2, 3, 4}
s19 = s17.difference(s18)
assert(s19.len == 1)
assert(s19.contains(1) == true)
assert(s19.contains(2) == false)

# ===== to_list =====
s20 = {1, 2, 3}
l = s20.to_list()
assert(l.len == 3)

# ===== join =====
s21 = {1, 2, 3}
j = s21.join(",")
assert(j.len > 0)

# ===== to_string =====
s22 = {1}
assert(s22.to_string().len > 0)

# ===== len =====
s23 = {1, 2, 3}
assert(s23.len == 3)

# ===== map =====
# set members preserve type, map receives original type elements
function addPrefix(x) {
  return "item_" + x
}
s24 = {1, 2, 3}
s25 = s24.map(addPrefix)
assert(s25.len == 3)
assert(s25.contains("item_1") == true)
assert(s25.contains("item_2") == true)

# ===== filter =====
# filter receives original type (int), use numeric predicate
function greaterThan5(x) {
  return x > 5
}
s26 = {1, 2, 10, 3}
s27 = s26.filter(greaterThan5)
assert(s27.len == 1)
assert(s27.contains(10) == true)

# filter with string members
function startsWithH(x) {
  return x[0] == "h"
}
s28 = {"hello", "world", "hi"}
s29 = s28.filter(startsWithH)
assert(s29.len == 2)
assert(s29.contains("hello") == true)
assert(s29.contains("hi") == true)