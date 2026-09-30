# Pin: stdout serialization across many writing coroutines. Every write
# statement must land as a contiguous line (no mid-line interleaving) and
# no writer may wedge the console (SPEC 13.3 stdout ownership). Set-based:
# the final marker proves the run drained; the per-writer sentinels prove
# every writer reached its last line. Console paths differ per platform
# (WriteConsole/console buffer on Windows, pipe/EAGAIN on POSIX) - this
# test runs identically on both and must not hang on either.
import time

WRITERS = 6
LINES = 40
done = atomic(0)
function LineWriter(id) {
    for i : range(LINES) {
        <: "W" + str(id) + "-seq" + str(i) + "-end" + str(id)
        if i % 10 == 0 {
            yield
        }
    }
    done.add(1)
    return LINES
}
hs = []
for i : range(WRITERS) {
    hs.append(co LineWriter(i + 1))
}
rs = waitAll(hs)
assert(done.get() == WRITERS, "all writers drained: " + str(done.get()))
assert(rs.len == WRITERS, "all writer results collected")
<: "ALLWRITERSDONE marker"
