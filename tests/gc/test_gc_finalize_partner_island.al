#!al
# Guard: a method-form __finalize whose attribute names a partner that the
# same collect round condemns must not resurrect a dead-object reference.
# The full-mode sweep extracts method-finalize members from the free list
# BEFORE the pin/free passes, but the partners they reference are freed in
# that same round; the drained finalizer then reads and unrefs a freed slot
# (dead-object bust: ref on freed object / RuntimeError object already
# freed). Contract pinned: the churn completes cleanly - the finalizer runs
# with either a live partner or a voided slot, never a dead one.
import gc
import time

class Node {
    val = 0
    back = void
}
class Watched {
    n = void
    log = void
    function __finalize() {
        v = -1
        if self.n != void {
            v = self.n.val
        }
        self.log = v
    }
}

function Make() {
    w = Watched()
    x = Node()
    w.n = x
    x.back = w
    arr = [w, x]
    return arr
}

holder = void
done = 0
for i : range(6) {
    holder = Make()
    holder = void
    gc.collect("full")
    time.sleep(0.01)
    done += 1
}
assert(done == 6, %"finalize churn must complete every round: reached {done} of 6")
<: "PASS finalize partner island guard\n"
