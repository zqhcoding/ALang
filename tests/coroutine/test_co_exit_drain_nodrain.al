#!al
# Guard: the AL_CO_EXIT_DRAIN=0 valve (companion to test_co_exit_drain.al,
# .env sets the valve). With the valve off, the single-executor form restores
# the drop-at-exit behavior: a child spawned immediately before main ends is
# dropped silently (exit 0). The valve's scope is the single-executor exit
# drain, so the deterministic assertion runs only there (AL_CO_MN=0, the
# single-worker test round); the parallel form's worker drain is unconditional
# and its child ordering is asynchronous, so nothing is asserted there.
import os

mn0 = os.getEnv("AL_CO_MN") == "0"
res = [0]
child = co (function() { res[0] = 42 })()
if mn0 {
    assert(res[0] == 0, "the valve off drops a child spawned at the very end of main, got res=" + str(res[0]))
}

<: "PASS exit drain off"
