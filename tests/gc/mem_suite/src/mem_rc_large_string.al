#!al
# RC/GC: large strings routed through the malloc fallback path (GcStringData
# larger than the slab's max bucket, > 8 KiB). These bypass the slab; the pool
# must still release them when the last reference drops, and repeated churn must
# not grow RSS. Also mix with small (slab) strings to exercise both paths.

big = ""

# Build a ~64 KiB string via repetition
i = 0
base = "abcdefghijklmnopqrstuvwxyz0123456789"
while i < 10 {
  big = big + base
  i = i + 1
}

# now ~360 bytes; grow via multiply to exceed slab bucket
j = 0
while j < 8 {
  big = big + big
  j = j + 1
}

assert(big.len > 90000)

ok = 0
i = 0
while i < 3000 {
  s = big + "suffix" + str(i)
  assert(s.len > 90000)
  small = "x" + str(i)
  assert(small.len >= 2)
  # s (large) and small (slab) both dropped here
  ok = ok + 1
  i = i + 1
}

# Large strings stored in containers, then container dropped
i = 0
while i < 2000 {
  arr = [big, big, big]
  assert(arr.len == 3 && arr[0].len > 90000)
  ok = ok + 1
  i = i + 1
}

assert(ok == 5000)
<: "done\n"