#!al
# Semantics lock for the string-subscript trace family (JIT coverage work).
#
# Locks the interpreter's ASCII-subscript contract that the future compiled
# LOAD_SUBSCRIPT_STRING path must replicate: `s[j]` inside a hot loop returns
# the exact single character, per-character equality against the source string
# holds, and a full rebuild-from-subscripts reproduces the string content.
# Runs in dual mode (.jitoff): JIT-on and --jit=disable must agree. Green
# before the trace support lands (the shape is untraceable today); becomes a
# load-bearing guard once the string-subscript trace compiles.

alpha = "abcdefghijklmnopqrstuvwxyz"

# 1. Exact char_at inner shape: count a chosen char across many windows.
outer = 500 : int
countA = 0 : int
countZ = 0 : int
o = 0 : int
while o < outer {
  j = 0 : int
  while j < 26 {
    c = alpha[j]
    if c == "a" {
      countA = countA + 1
    } else {
      if c == "z" {
        countZ = countZ + 1
      }
    }
    j = j + 1
  }
  o = o + 1
}
assert(countA == outer, "each window contains exactly one 'a', got: " + str(countA))
assert(countZ == outer, "each window contains exactly one 'z', got: " + str(countZ))

# 2. Full rebuild from subscripts reproduces the source content.
rebuilt = ""
j = 0 : int
while j < alpha.len {
  rebuilt = rebuilt + alpha[j]
  j = j + 1
}
assert(rebuilt == alpha, "rebuild-from-subscripts must reproduce the source")

# 3. First/last char via positive and wrapped-negative indices.
assert(alpha[0] == "a")
assert(alpha[25] == "z")
assert(alpha[-1] == "z")
assert(alpha[-26] == "a")

# 4. Repeated reads of the same index in a hot loop are stable.
hits = 0 : int
i = 0 : int
while i < 10000 {
  if alpha[3] == "d" {
    hits = hits + 1
  }
  i = i + 1
}
assert(hits == 10000, "alpha[3] must stay 'd' across 10000 reads")

<: "PASS: test_str_subscript_ascii_equiv"
