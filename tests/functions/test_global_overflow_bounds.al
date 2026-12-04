#!al
# Guard: the global builtin overflow family is bounded. range() derives its
# element count in unsigned arithmetic so the accumulator cannot wrap past
# the int64 limits, repr() truncates self-referencing containers at the same
# depth bound the print path uses instead of overflowing the native stack,
# explicit iter()/next() walks terminate over shrunk and grown dict/set
# sources, and assert() with no condition is a TypeError instead of an
# out-of-bounds stack read.
import sys

failures = ""

# Arm 1: range near the int64 limits stays finite and correct.
r1 = range(1, 5, 9223372036854775807)
if str(r1) != "[1]" {
    failures += "range(1, 5, INT64_MAX) wrapped; got: " + str(r1) + "; "
}
r2 = range(9223372036854775806, 9223372036854775807, 2)
if str(r2) != "[9223372036854775806]" {
    failures += "range near INT64_MAX did not terminate; got: " + str(r2) + "; "
}
minI64 = -9223372036854775807 - 1
r3 = range(minI64 + 1, minI64, -1)
if str(r3) != "[" + str(minI64 + 1) + "]" {
    failures += "negative range near INT64_MIN wrapped; got: " + str(r3) + "; "
}
r4 = range(3, 0, -1)
if str(r4) != "[3, 2, 1]" {
    failures += "plain descending range broke; got: " + str(r4) + "; "
}
r5 = range(0, 10, 3)
if str(r5) != "[0, 3, 6, 9]" {
    failures += "plain stepped range broke; got: " + str(r5) + "; "
}

# Arm 2: self-referencing containers render with the bounded rendering.
l = [1]
l.append(l)
rl = repr(l)
if !rl.contains("<...>") {
    failures += "self-referencing list repr did not truncate; got: " + str(rl.len()) + " chars; "
}
d = {"k": 1}
d.put("self", d)
rd = repr(d)
if !rd.contains("<...>") {
    failures += "self-referencing dict repr did not truncate; got: " + str(rd.len()) + " chars; "
}

# Arm 3: explicit iteration over a shrunk/grown dict and set terminates.
d2 = {"a": 1, "b": 2, "c": 3}
it = iter(d2)
next(it)
d2.remove("c")
next(it)
stopped = false
try {
    next(it)
    next(it)
} catch e : StopIteration {
    stopped = true
}
if !stopped {
    failures += "shrunk dict iteration did not reach StopIteration; "
}
s = {1, 2, 3}
its = iter(s)
next(its)
s.remove(3)
next(its)
stopped = false
try {
    next(its)
    next(its)
} catch e : StopIteration {
    stopped = true
}
if !stopped {
    failures += "shrunk set iteration did not reach StopIteration; "
}

# Arm 4: assert() with no condition is a TypeError.
raised = false
try {
    assert()
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "assert() with no condition did not raise TypeError; "
}

assert(failures == "", failures)
<: "test_global_overflow_bounds: PASS"
