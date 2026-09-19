#!al
# GC: cycles through dict keys and set members under the closed key/member
# contract (SPEC 10.1 / 18.6: containers cannot be dict keys or set members).
# A dict whose class-instance key holds a back-pointer to the dict, a set
# whose class-instance member references the set back, and a dict whose value
# slot references itself. RC leaves refcount >= 1; sweep must trace key slots,
# set members and value slots to break these.

class Key {
  name = "k"
  back = void
}

ok = 0

# Interleave the three cycle types so slab arena growth for each size class
# happens once at the start of the run and then stabilizes, instead of
# phased growth at each loop boundary (which the verdict's slope analysis
# misreads as a leak).
i = 0
while i < 200000 {
  # dict key object -> back-pointer to dict (cycle through key slot)
  k = Key()
  d = {k: "v"}
  k.back = d
  assert(d.len == 1)

  # set member object -> back-pointer to set (cycle through member slot)
  k2 = Key()
  s = {k2, 2}
  k2.back = s
  assert(s.len == 2)

  # dict value self-reference (cycle through value slot)
  m = {"a": 1}
  m["self"] = m
  assert(m.len == 2)

  ok = ok + 3
  i = i + 1
}

assert(ok == 600000)
<: "done\n"
