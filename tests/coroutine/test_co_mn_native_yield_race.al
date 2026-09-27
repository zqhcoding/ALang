#!al
# Regression: lost native-call yield under the M:N parallel runtime.
#
# A native module park (fs.readFile -> CoroBlockWithCleanup) publishes
# CORO_WAITING and returns a placeholder; the post-native-call yield check in
# the VM re-reads the coroutine state to decide the park teardown. A completion
# waking the coroutine from another thread (CoroCompletionHub posting through
# the event loop -> CoroUnblock) can win the WAITING->READY CAS between the
# publication and that re-read: the check then saw READY, skipped the rewind,
# and the coroutine resumed as if the native call had completed synchronously -
# the yield was lost and the reader observed an empty placeholder result.
#
# The fix extends every post-native-call yield check with the parkTeardown
# marker (armed before the WAITING publication, cleared only by the slice-end
# teardown), so the teardown runs even when the wake already flipped the state.
#
# The workload parks concurrently from several coroutines on a tight loop so
# wakeups land inside the race window; run under AL_CO_SCHED_STRESS=on to
# widen the windows further.
import fs

FILES = []
i = 0
while i < 8 {
    p = "/tmp/al_fs_yield_race_f" + str(i) + ".txt"
    fs.writeFile(p, "payload-" + str(i))
    FILES.append(p)
    i = i + 1
}

function ReadLoop(files, rounds) {
    n = 0
    k = 0
    while k < rounds {
        for p : files {
            content = fs.readFile(p)
            if content.len == 0 {
                return -1 - k * 8 - n
            }
            n = n + 1
        }
        k = k + 1
    }
    return n
}

ROUNDS = 25
cis = []
i = 0
while i < 8 {
    cis.append(co ReadLoop(FILES, ROUNDS))
    i = i + 1
}

bad = []
for c : cis {
    r = c.result
    if r != 8 * ROUNDS {
        bad.append(r)
    }
}

assert(bad.len == 0, %"lost native yield: readers returned wrong counts, expected all {8 * ROUNDS}, bad={bad}")
<: "native yield race tests passed"
