#!al
# Guard: slice step overflow safety across the slice machinery. An extreme
# step used to wrap the loop counter past the range on its first increment
# (signed overflow) and then index far outside the storage. Every shape -
# list.slice, subscript slices over lists, strings and bytes, both step
# directions - now yields the same element sequence as a clamped step with
# no overflow, and normal slicing is unchanged.
a = [1, 2, 3, 4, 5, 6, 7]
BIG_POS = 9223372036854775807
BIG_NEG = -9223372036854775807 - 1

# list.slice, positive and negative step overflow (each yields one element).
r = a.slice(5, 6, BIG_POS)
assert(r.len == 1 && r[0] == 6, %"slice(5,6,INT64_MAX) must yield [6], got: {r}")
r = a.slice(5, 0, BIG_NEG)
assert(r.len == 1 && r[0] == 6, %"slice(5,0,INT64_MIN) must yield [6], got: {r}")

# Subscript slices over a list.
r = a[1:3:BIG_POS]
assert(r.len == 1 && r[0] == 2, %"a[1:3:INT64_MAX] must yield [2], got: {r}")
r = a[3:0:BIG_NEG]
assert(r.len == 1 && r[0] == 4, %"a[3:0:INT64_MIN] must yield [4], got: {r}")

# Strings share the machinery (codepoint stepping).
t = "abcdefg"
assert(t[1:3:BIG_POS] == "b", %"string forward overflow step must yield one char")
assert(t[3:0:BIG_NEG] == "d", %"string reverse overflow step must yield one char")

# Bytes share the machinery.
b = b"abcdefg"
assert(b[1:3:BIG_POS].len == 1, %"bytes forward overflow step must yield one byte")
assert(b[3:0:BIG_NEG].len == 1, %"bytes reverse overflow step must yield one byte")

# Normal slicing is unchanged.
r = a[1:5:2]
assert(r.len == 2 && r[0] == 2 && r[1] == 4, %"normal forward step must be unchanged, got: {r}")
r = a[5:0:-2]
assert(r.len == 3 && r[0] == 6 && r[1] == 4 && r[2] == 2, %"normal reverse step must be unchanged, got: {r}")
r = a[1:6:3]
assert(r.len == 2 && r[0] == 2 && r[1] == 5, %"step equal to a multiple of the span must be unchanged, got: {r}")

<: "PASS: slice step overflow safety"
