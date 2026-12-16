#!al
# Upvalue allocations count toward the GC trigger: a program that creates and
# drops capturing closures without allocating any slab object still drives
# collection rounds (each MakeN call allocates an upvalue for the captured
# parameter). The child churns 60000 closures capturing ints only - nothing
# else allocates - and the parent counts the GCSTATS round lines: without the
# upvalue accounting the child fires zero rounds after startup and the dead
# upvalues are never reaped.
import os
import sys
import time

childMode = os.getEnv("AL_GC_UPV_CHILD", "") == "1"

if childMode {
    function MakeN(n) {
        return function() {
            return n
        }
    }

    # 300k closures capture ints only: no slab object is allocated, so without
    # upvalue allocations counting into the trigger no round is ever requested
    # (pre-fix the count stayed flat after startup). Periodic real micro-parks
    # are safepoint arrivals: without them the interpreter loop coalesces every
    # requested round into one arrival at loop exit (a zero-duration sleep does
    # not park at all), and the round count below would measure cadence instead
    # of the trigger.
    i = 0
    <: "CHURN-START\n"
    while i < 300000 {
        f = MakeN(i)
        if i % 100000 == 7 {
            assert(f() == i, "closure capture stays correct under churn")
        }
        if i % 50000 == 0 {
            time.sleep(0.01)
        }
        i += 1
    }
    <: "CHURN-END\n"
    <: "PASS upvalue churn\n"
} else {
    os.setEnv("AL_VM_WATCHDOG", "off")
    os.setEnv("AL_GC_UPV_CHILD", "1")
    os.setEnv("AL_GC_STATS", "1")
    # Fixed threshold: every 100 allocations trips a request, so the round
    # count measures the accounting itself, not the adaptive threshold's
    # pacing under suite load. Without the upvalue accounting the child's
    # slab volume (~50 startup objects) never reaches 100 after the startup
    # round; with it the 300k upvalue allocations trip thousands of times
    # and the pacing interval admits a steady stream of rounds.
    os.setEnv("AL_GC_THRESHOLD", "100")
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS upvalue churn"), %"child did not pass:\n{text}")

    # Count the rounds that ran strictly DURING the churn window (between the
    # markers): startup rounds must not count, or a fixed threshold trip at
    # module init would blur the pre/post-fix signal.
    s0 = text.find("CHURN-START")
    s1 = text.find("CHURN-END")
    window = text.slice(s0, s1)
    rounds = 0
    for ln : window.split("\n") {
        if ln.contains("[GCSTATS]") {
            rounds += 1
        }
    }
    print(%"gc rounds during closure-only churn: {rounds}")
    assert(rounds >= 2, %"closure churn must drive collection rounds (upvalue allocations count toward the trigger), saw {rounds}")
    print("upvalue alloc-trigger guard complete")
}
