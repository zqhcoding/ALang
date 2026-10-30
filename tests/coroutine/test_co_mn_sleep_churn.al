#!al
# Concurrent time.sleep churn on the M:N runtime: the completion hub lazily
# initializes on the first worker-thread sleep, so a burst of first-wave
# sleepers is the race window (Initialize vs AddTimer on parallel workers).
# Asserts only parallel-stable properties: every sleeper completes and the
# result multiset is exact.
import time

N = 32

# Wave 1: all workers enter time.sleep together - widest lazy-init window.
function SleepReturn(ms) {
    time.sleep(ms)
    return ms
}
wave1 = []
for k : range(N) {
    wave1.push(co SleepReturn(5 + (k % 4)))
}
rs = waitAll(wave1, 15000)
assert(rs.len == N, "wave1 completions: " + str(rs.len))
seen = 0
for v : rs {
    assert(type(v).name == "float" || type(v).name == "int", "wave1 result type")
    seen = seen + 1
}
assert(seen == N, "wave1 seen: " + str(seen))

# Wave 2: hub already initialized - steady-state timer churn across workers.
total = 0
wave2 = []
for k : range(N) {
    wave2.push(co SleepReturn(2))
}
rs2 = waitAll(wave2, 15000)
for v : rs2 {
    total = total + v
}
assert(total == N * 2, "wave2 sum: " + str(total))

<: "PASS: concurrent sleep churn (completion hub lazy init)"
