#!al
# Guard: continue on the last iteration must not disarm the enclosing try
# handler for the code after the loop inside the same try body (same family
# as break-inside-try). Today the post-loop throw escapes the catch.
# See reviews/issues/ for the matching entry.

try {
    for x : [1, 2, 3] {
        if (x == 3) {
            continue
        }
        print("visit " + str(x))
    }
    throw "after-loop"
} catch e {
    assert(str(e) == "after-loop", "post-loop throw must be caught: " + str(e))
    exit(0)
}
assert(false, "catch block was skipped -- handler was disarmed by continue")
