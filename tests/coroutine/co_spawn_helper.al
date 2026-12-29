#!al
# Module helper for the co-spawn guard: exports a plain function and a
# counter the spawned coroutine mutates. The counter is an atomic because
# the concurrent-spawn section schedules several Bump bodies at once and a
# plain array-cell read-modify-write loses increments when the scheduler
# interleaves two bodies between the read and the write.
spawnCount = atomic(0)

function Bump(n) {
    spawnCount.add(1)
    return n + 1
}
