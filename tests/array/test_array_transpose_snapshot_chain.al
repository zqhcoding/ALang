#!al
# Guard: every transpose must return an independent snapshot. The second-level
# transpose used to return the live source object itself: t2 == m after
# t = m.T, so mutating t was visible through t2 and the transpose semantics
# were lost. Snapshots are taken when the array is built and writes through
# set are mirrored into them, so a.T always equals the transpose of a.
import array

m = array.ndarray([[1.0, 2.0], [3.0, 4.0]])
t = m.T
assert(t != m, "first transpose must be a snapshot")
t.set(0, 1, 77.0)
t2 = t.T
assert(t2 != m, "second transpose returned the live source object")
assert(t2 != t, "second transpose returned its own source")
# t is [[1, 77], [2, 4]] after the write, so its transpose has 2 at [0][1]
# (SPEC 8, transpose: an independent snapshot of the array's data).
assert(t2.toList()[0][1] == 2.0, "t2 must equal transpose(t): " + str(t2.toList()))
assert(m.toList()[0][1] == 2.0, "the source must stay untouched")

# A write on the source is mirrored into its transpose.
m.set(0, 1, 9.0)
assert(m.T.toList()[1][0] == 9.0, "a.T mirrors writes made through set: " + str(m.T.toList()))
assert(m.T.T.toList()[0][1] == 9.0, "a.T.T mirrors writes made through set")
println("PASS transpose snapshot chain")
