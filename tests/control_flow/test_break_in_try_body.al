#!al
# Guard: break inside the try region must not disarm the try handler for the
# code that lexically follows the loop inside the same try body.
#
# CompileBreak emits Inst_TryExit once per enclosing try using the compiler's
# global try depth, and the loop-exit jump target is still lexically inside
# the try region; the VM pops the handler unconditionally. Today the throw
# after the loop escapes the catch (uncaught RuntimeError). Desired: the
# catch fires and the program exits 0.
# See reviews/issues/ for the matching entry.

try {
    while (true) {
        break
    }
    throw "boom"
} catch e {
    assert(str(e) == "boom", "throw after the loop must still be caught: " + str(e))
    exit(0)
}
assert(false, "catch block was skipped -- handler was disarmed by break")
