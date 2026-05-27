# Test: Set heterogeneous member types and type preservation
# Covers: float, bool, mixed-type members, pop() type preservation,
#         to_list() type preservation, contains reverse mismatch,
#         map/filter with float/mixed-type, union/intersection/difference mixed-type,
#         class object members

# ===== float members =====
s1 = {1.5, 2.5, 3.5}
assert(s1.len == 3)
assert(s1.contains(1.5) == true)
assert(s1.contains(2.5) == true)
assert(s1.contains(1) == false)  # int 1 != float 1.0
assert(s1.contains(1.0) == false)  # float 1.0 != float 1.5

# ===== bool members =====
s2 = {true, false}
assert(s2.len == 2)
assert(s2.contains(true) == true)
assert(s2.contains(false) == true)
assert(s2.contains(1) == false)  # int 1 != bool true

# ===== mixed-type members in same set =====
s3 = {1, "1", 2.5, true}
assert(s3.len == 4)
assert(s3.contains(1) == true)
assert(s3.contains("1") == true)
assert(s3.contains(2.5) == true)
assert(s3.contains(true) == true)

# ===== int 1 vs float 1.0 vs bool true vs string "1" are all distinct =====
s4 = {1, 1.0, true, "1"}
assert(s4.len == 4)
assert(s4.contains(1) == true)
assert(s4.contains(1.0) == true)
assert(s4.contains(true) == true)
assert(s4.contains("1") == true)

# ===== pop() preserves original type =====
s5 = {1, 2, 3}
p = s5.pop()
assert(s5.len == 2)
# pop should return an int, verify by checking arithmetic works
assert(p + 0 == p)  # int arithmetic works on popped value

s6 = {"hello", "world"}
p2 = s6.pop()
assert(s6.len == 1)
assert(p2.len > 0)  # string length works on popped value

s7 = {1.5, 2.5}
p3 = s7.pop()
assert(s7.len == 1)
assert(p3 > 1.0)  # float comparison works on popped value

s8 = {true, false}
p4 = s8.pop()
assert(s8.len == 1)
assert(p4 == true || p4 == false)

# ===== to_list() preserves original types =====
s9 = {1, 2, 3}
l1 = s9.to_list()
assert(l1.len == 3)
# Verify int members come back as ints by checking arithmetic
for elem : l1 {
  assert(elem + 0 == elem)  # int arithmetic
}

s10 = {"a", "b"}
l2 = s10.to_list()
assert(l2.len == 2)
for elem : l2 {
  assert(elem.len == 1)  # string length
}

s11 = {1.5, 2.5}
l3 = s11.to_list()
assert(l3.len == 2)
for elem : l3 {
  assert(elem > 0.0)  # float comparison
}

s12 = {true, false}
l4 = s12.to_list()
assert(l4.len == 2)

# ===== contains reverse mismatch: string set checked with int =====
s13 = {"1", "2", "3"}
assert(s13.contains("1") == true)
assert(s13.contains(1) == false)  # int 1 not in string set
assert(s13.has(2) == false)

# ===== add with different types =====
s14 = set()
s14.add(1)
s14.add("hello")
s14.add(2.5)
s14.add(true)
assert(s14.len == 4)
assert(s14.contains(1) == true)
assert(s14.contains("hello") == true)
assert(s14.contains(2.5) == true)
assert(s14.contains(true) == true)

# ===== remove with different types =====
s15 = {1, "1", 2.5, true}
s15.remove(1)
assert(s15.len == 3)
assert(s15.contains(1) == false)
assert(s15.contains("1") == true)
s15.remove(true)
assert(s15.len == 2)
assert(s15.contains(true) == false)

# ===== copy preserves types =====
s16 = {1, "hello", 2.5, true}
s17 = s16.copy()
assert(s17.len == 4)
assert(s17.contains(1) == true)
assert(s17.contains("hello") == true)
assert(s17.contains(2.5) == true)
assert(s17.contains(true) == true)

# ===== map with float members =====
function doubleFloat(x) {
  return x * 2.0
}
s18 = {1.5, 2.5}
s19 = s18.map(doubleFloat)
assert(s19.len == 2)
assert(s19.contains(3.0) == true)
assert(s19.contains(5.0) == true)

# ===== filter with float members =====
function greaterThanTwo(x) {
  return x > 2.0
}
s20 = {1.5, 2.5, 3.5}
s21 = s20.filter(greaterThanTwo)
assert(s21.len == 2)
assert(s21.contains(2.5) == true)
assert(s21.contains(3.5) == true)

# ===== map on mixed-type set =====
function toStringElem(x) {
  return x + ""
}
s22 = {1, "hello", 2.5}
s23 = s22.map(toStringElem)
assert(s23.len == 3)

# ===== filter on mixed-type set =====
function isIntOrString(x) {
  # Use type-preserving check: int + 0 == int, string has .len
  if x + 0 == x {
    return true
  }
  return false
}

# ===== union with mixed-type sets =====
s24 = {1, 2}
s25 = {"2", 3}
s26 = s24.union(s25)
assert(s26.len == 4)  # {1, 2, "2", 3}
assert(s26.contains(1) == true)
assert(s26.contains(2) == true)
assert(s26.contains("2") == true)
assert(s26.contains(3) == true)

# ===== intersection with mixed-type sets =====
s27 = {1, 2, 3}
s28 = {2, "3", 4}
s29 = s27.intersection(s28)
assert(s29.len == 1)
assert(s29.contains(2) == true)
assert(s29.contains(3) == false)  # int 3 not in s28, s28 has string "3"

# ===== difference with mixed-type sets =====
s30 = {1, 2, 3}
s31 = {2, "3", 4}
s32 = s30.difference(s31)
assert(s32.len == 2)
assert(s32.contains(1) == true)
assert(s32.contains(3) == true)  # int 3 is kept since s31 has string "3", not int 3

# ===== set intrinsic with mixed-type args =====
s33 = set(1, "hello", 2.5, true)
assert(s33.len == 4)
assert(s33.contains(1) == true)
assert(s33.contains("hello") == true)
assert(s33.contains(2.5) == true)
assert(s33.contains(true) == true)

# ===== class object as set member =====
class Tag {
  name = ""
}
t1 = Tag()
t1.name = "important"
t2 = Tag()
t2.name = "urgent"
s34 = {t1, t2}
assert(s34.len == 2)
assert(s34.contains(t1) == true)
assert(s34.contains(t2) == true)
assert(s34.contains(Tag()) == false)  # different object instance

# ===== join with mixed-type members =====
s35 = {1, "a", true}
j = s35.join(",")
assert(j.len > 0)

# ===== to_string with mixed-type members =====
s36 = {1, "hello"}
s = s36.to_string()
assert(s.len > 0)