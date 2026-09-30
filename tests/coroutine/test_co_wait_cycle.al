# Mutual coroutine waits (A waits B, B waits A) must surface as a catchable
# error in both coroutines. The parallel runtime used to park both forever
# (silent hang); the single-worker runtime aborted inside the nested pump's
# double-run guard.
import time

ha = void
hb = void
caught = atomic(0)

function A() {
    extern hb, caught
    try {
        hb.wait(5000)
    } catch e {
        caught.add(1)
    }
    return "a"
}

function B() {
    extern ha, caught
    try {
        ha.wait(5000)
    } catch e {
        caught.add(1)
    }
    return "b"
}

ha = co A()
hb = co B()
ra = ha.wait(8000)
rb = hb.wait(8000)
assert(ra == "a" && rb == "b", "both coroutines must finish")
# The SECOND parker detects the cycle (the first's wait then completes
# normally once the second dies) - the contract is deadlock-freedom with a
# catchable error, never a hang or a process abort.
assert(caught.get() >= 1, "at least one side must observe the wait-cycle error, got " + str(caught.get()))

<: "PASS mutual wait cycle is a catchable error"
