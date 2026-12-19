#!al
# Guard: every transpose must return an independent snapshot. The second-level
# transpose used to return the live source object itself: t2 == m after
# t = m.T, so mutating t was visible through t2 and the transpose semantics
# were lost.
import array

m = array.ndarray([[1.0, 2.0], [3.0, 4.0]])
t = m.T
assert(t != m, "first transpose must be a snapshot")
t.set(0, 1, 77.0)
t2 = t.T
assert(t2 != m, "second transpose returned the live source object")
assert(t2 != t, "second transpose returned its own source")
assert(t2.toList()[0][1] == 3.0, "t2 must equal transpose(t): " + str(t2.toList()))
assert(m.toList()[0][1] == 2.0, "the source must stay untouched")
println("PASS transpose snapshot chain")
