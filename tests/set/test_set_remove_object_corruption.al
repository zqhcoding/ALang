# Test: set.remove corrupts lookups for remaining OBJECT members
#
# Bug: when a set holds class-object members, removing the FIRST-inserted
# object breaks contains() for every remaining object member, while
# len() still reports the correct size. Removing a later-inserted object
# behaves correctly, and value-type members (int/string) are unaffected.
#
# Observed (buggy):
#   2 objects, remove first:  contains(first)=false contains(second)=false len=1
#   3 objects, remove first:  all remaining contains()=false             len=2
# Expected:
#   remaining members stay findable; only the removed member drops out.
#
# Self-contained: no external imports.

# ===== control: value-type members are unaffected =====
si = set()
si.add(1)
si.add(2)
si.remove(1)
assert(si.contains(2) == true)
assert(si.contains(1) == false)
assert(si.len == 1)

ss = set()
ss.add("a")
ss.add("b")
ss.remove("a")
assert(ss.contains("b") == true)
assert(ss.len == 1)

# ===== control: removing the LAST-inserted object is correct =====
class Node {
    name = ""
}

x = Node()
x.name = "x"
y = Node()
y.name = "y"

s1 = set()
s1.add(x)
s1.add(y)
s1.remove(y)
assert(s1.contains(x) == true)
assert(s1.contains(y) == false)
assert(s1.len == 1)

# ===== bug: removing the FIRST-inserted object breaks remaining lookups =====
s2 = set()
s2.add(x)
s2.add(y)
s2.remove(x)
# len is correct, but the surviving member is no longer findable
assert(s2.len == 1)
assert(s2.contains(y) == true)
assert(s2.contains(x) == false)

# ===== bug scale: three objects, remove the first =====
a = Node()
a.name = "a"
b = Node()
b.name = "b"
c = Node()
c.name = "c"

s3 = set()
s3.add(a)
s3.add(b)
s3.add(c)
assert(s3.contains(a) == true)
assert(s3.contains(b) == true)
assert(s3.contains(c) == true)
s3.remove(a)
assert(s3.len == 2)
assert(s3.contains(b) == true)
assert(s3.contains(c) == true)
assert(s3.contains(a) == false)

<: "all assertions passed\n"
