# Test: Set creation and literal syntax
# Covers: {1, 2, 3}, set() intrinsic, variable elements, expression elements, dedup

# ===== set literal =====
s1 = {1, 2, 3}
assert(s1.len == 3)
assert(s1.contains(1) == true)
assert(s1.contains(2) == true)
assert(s1.contains(3) == true)

# ===== empty set via set() intrinsic =====
s2 = set()
assert(s2.len == 0)
assert(s2.empty() == true)

# ===== set() intrinsic with args =====
s3 = set(10, 20, 30)
assert(s3.len == 3)
assert(s3.contains(10) == true)

# ===== deduplication (same type) =====
s4 = {1, 1, 2, 2, 3, 3}
assert(s4.len == 3)
assert(s4.contains(1) == true)

# ===== single-element set =====
s5 = {42}
assert(s5.len == 1)
assert(s5.contains(42) == true)

# ===== string elements =====
s6 = {"hello", "world", "hello"}
assert(s6.len == 2)

# ===== variable elements =====
x = 100
s7 = {x}
assert(s7.contains(100) == true)

# ===== expression elements =====
s8 = {1 + 1, 2 * 3}
assert(s8.contains(2) == true)
assert(s8.contains(6) == true)

# ===== mixed type elements (int and string are distinct) =====
s9 = {1, "1"}
assert(s9.len == 2)  # int 1 and string "1" are distinct members
assert(s9.contains(1) == true)
assert(s9.contains("1") == true)

# ===== int elements =====
s10 = {1, 2, 3}
assert(s10.contains(1) == true)
assert(s10.contains(2) == true)
assert(s10.contains(3) == true)
assert(s10.contains(99) == false)

# ===== string "1" is different from int 1 =====
assert(s10.contains("1") == false)

# ===== set returned from function =====
function MakeSet() {
  return {1, 2, 3}
}
s11 = MakeSet()
assert(s11.len == 3)