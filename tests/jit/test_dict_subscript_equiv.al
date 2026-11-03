#!al
# Semantics lock for dict subscript load/store in hot-loop shapes (JIT work).
#
# The dict-subscript trace support adds LOAD/STORE_SUBSCRIPT_DICT helper IR
# with an int-key fast path and element-type guards; this pins the interpreter
# contract those helpers and side-exits must land in: overwrite semantics,
# KeyError on missing keys, string-key loads/stores, and per-key value type
# changes (int -> float -> string) with every step readable. Dual mode (.jitoff).

# -- exact dict_get_set build/load shape
outer = 1000 : int
sum = 0 : int
o = 0 : int
while o < outer {
  d = {}
  j = 0 : int
  while j < 10 {
    d[j] = j * 2
    j = j + 1
  }
  j = 0 : int
  while j < 10 {
    sum = sum + d[j]
    j = j + 1
  }
  o = o + 1
}
assert(sum == outer * 90, "sum of 0,2,..,18 per window, got: " + str(sum))

# -- overwrite semantics
d = {}
d[0] = 5
d[0] = 7
assert(d[0] == 7, "overwrite replaces the value")
assert(d.len == 1, "overwrite does not grow the dict")

# -- missing key throws KeyError
missing = false
try {
  d[99]
} catch e : KeyError {
  missing = true
}
assert(missing, "d[99] on a dict without 99 must throw KeyError")

# -- string keys in a hot loop
ds = {}
sumS = 0 : int
i = 0 : int
while i < 100 {
  key = "k" + str(i % 10)
  ds[key] = i
  sumS = sumS + ds[key]
  i = i + 1
}
assert(sumS > 0, "string-key hot loop accumulates")
assert(ds.len == 10, "ten distinct string keys")

# -- value type change at one key: int -> float -> string
dv = {}
dv[1] = 5
assert(dv[1] == 5)
dv[1] = 2.5
assert(dv[1] == 2.5, "float value readable after int")
dv[1] = "s"
assert(dv[1] == "s", "string value readable after float")

# -- negative int keys
dn = {}
dn[-1] = 9
dn[-100] = 90
assert(dn[-1] == 9)
assert(dn[-100] == 90)

<: "PASS: test_dict_subscript_equiv"
