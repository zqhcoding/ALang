#!al
# Semantics lock for dict key-type variety in hot loops (JIT coverage).
#
# The dict-store/load trace helpers fast-path INT keys and must side-exit to
# the interpreter for every other key type; this pins that non-int keys
# (string, bool, float) store and load correctly through the generic path and
# that key types stay distinct from one another. Dual mode (.jitoff).

d = {}

# -- int keys
d[1] = "one"
assert(d[1] == "one")

# -- string keys
d["x"] = 10
d["y"] = 20
assert(d["x"] + d["y"] == 30)

# -- bool keys are distinct from int keys
d[true] = 1
d[false] = 0
assert(d[true] == 1)
assert(d[false] == 0)
assert(d[1] == "one", "bool true does not collide with int key 1")

# -- float keys
d[1.5] = 7
assert(d[1.5] == 7)

# -- hot loop mixing key types each iteration
sum = 0 : int
i = 0 : int
while i < 500 {
  dm = {}
  dm[0] = i
  dm["k"] = i * 2
  dm[true] = i * 3
  sum = sum + dm[0] + dm["k"] + dm[true]
  i = i + 1
}
assert(sum == 6 * (499 * 500 / 2), "sum of i + 2i + 3i = 6i over 500 iters, got: " + str(sum))

# -- missing key per type throws KeyError
m = false
try {
  d["zz"]
} catch e : KeyError {
  m = true
}
assert(m, "missing string key")
m = false
try {
  d[12345]
} catch e : KeyError {
  m = true
}
assert(m, "missing int key")

<: "PASS: test_dict_key_type_equiv"
