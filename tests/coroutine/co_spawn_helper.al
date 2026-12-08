#!al
# Module helper for the co-spawn guard: exports a plain function and a
# counter box the spawned coroutine mutates.
spawnCount = [0]

function Bump(n) {
    spawnCount[0] = spawnCount[0] + 1
    return n + 1
}
