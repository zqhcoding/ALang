#!al
# Guard: intrinsic call offset packing. The keyword-argument form packed
# (posCount << 20) | kwPairCount into the CallIntrin offset, but a kw-only
# call encodes to the same number as a plain positional call with kwPairCount
# args - `sorted(key=f)` dispatched with the first keyword-name string slot
# read as the intrinsic descriptor (arbitrary intrinsic by address bits,
# including exit). The packed form now carries a marker bit, which also makes
# plain arg counts >= 2^20 (container literals) decode exactly instead of
# being read as packed counts.

kf = function(x) { return -x }

# Mixed pos+kw keyword calls (the common shapes) must sort correctly.
assert(str(sorted([3, 1, 2], key = kf)) == "[3, 2, 1]", %"sorted(key=) must sort by the key, saw {sorted([3, 1, 2], key = kf)}")
assert(str(sorted([3, 1, 2], reverse = true)) == "[3, 2, 1]", %"sorted(reverse=) must reverse, saw {sorted([3, 1, 2], reverse = true)}")
assert(str(sorted([3, 1, 2])) == "[1, 2, 3]", %"plain sorted must stay positional")

# Kw-only call: no list to sort, must raise like a missing-argument call -
# never dispatch by the keyword-name slot's bits.
threw = ""
try {
  s = sorted(key = kf)
} catch e : TypeError {
  threw = "TypeError"
} catch e {
  threw = type(e).name
}
assert(threw == "TypeError", %"kw-only sorted must raise TypeError, saw {threw}")

# (Positional-only intrinsics reject keyword arguments at compile time -
# "intrinsic function ... does not support keyword arguments" - so only
# sorted() can reach the VM with a packed offset.)

print("intrinsic kw dispatch guard complete")
