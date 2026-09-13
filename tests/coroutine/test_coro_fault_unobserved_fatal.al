#!al
# Pin: a faulted coroutine that nobody observes kills the process at the next
# scheduling point with the original error (Go-panic-like semantics). The
# SPEC does not define unobserved-fault behavior (ambiguity recorded in
# reviews/issues/ with a ruling proposal); this pins the current contract so
# any change to it is a conscious decision.

import time

function BoomQuiet() {
    throw "silent-victim"
}

c = co BoomQuiet()
time.sleep(0.2)
print("unreachable")
<: "unreachable"
