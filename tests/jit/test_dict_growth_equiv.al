#!al
# Semantics lock for dict growth (rehash) inside hot loops (JIT coverage).
#
# The dict-store trace helper allocates on rehash; this pins that growth past
# the initial capacity keeps every stored value readable and that TWO dict
# bases interleaved in one hot loop stay independent (the base-rematerial-
# ization probe for the compiled path). Dual mode (.jitoff).

# -- single dict grown well past initial capacity
big = {}
i = 0 : int
sum = 0 : int
while i < 5000 {
  big[i] = i * 3
  sum = sum + big[i]
  i = i + 1
}
assert(sum == 3 * (4999 * 5000 / 2), "sum over 5000 grown entries, got: " + str(sum))
assert(big.len == 5000, "final size")

# -- interleaved bases in one loop: values must not cross
d1 = {}
d2 = {}
i = 0 : int
sum1 = 0 : int
sum2 = 0 : int
while i < 2000 {
  d1[i] = i
  d2[i] = i * 100
  sum1 = sum1 + d1[i]
  sum2 = sum2 + d2[i]
  i = i + 1
}
assert(sum1 == 1999 * 2000 / 2, "d1 values")
assert(sum2 == 100 * (1999 * 2000 / 2), "d2 values")
assert(d1.len == 2000)
assert(d2.len == 2000)

# -- two dicts written with the same keys in alternating order
a = {}
b = {}
i = 0 : int
while i < 500 {
  a[i] = i + 1
  b[i] = i + 2
  i = i + 1
}
i = 0 : int
cross = 0 : int
while i < 500 {
  cross = cross + a[i] + b[i]
  i = i + 1
}
assert(cross == (1 + 2) * 500 + 2 * (499 * 500 / 2), "combined reads, got: " + str(cross))

<: "PASS: test_dict_growth_equiv"
