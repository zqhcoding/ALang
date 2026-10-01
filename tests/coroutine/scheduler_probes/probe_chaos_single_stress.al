# Repro driver for the mn_chaos single-worker+stress starvation face
# (issue #115): with AL_CO_MAXPROCS=1 + AL_CO_SCHED_STRESS=on the worker
# group latches at a deterministic stuck snapshot and the allocation-churn
# floor (c >= 100) is missed on ~40% of runs. Pre-existing since the stage
# 7.5 audit baseline; not introduced by any fix batch. The single-worker
# dedicated single-worker effort must drive the fail count to zero.
#
# Run from the repo root:
#   output/bin/al tests/coroutine/scheduler_probes/probe_chaos_single_stress.al
import os

os.setEnv("AL_CO_MAXPROCS", "1")
os.setEnv("AL_CO_SCHED_STRESS", "on")

chaos = "tests/coroutine/test_co_mn_chaos.al"
rounds = 5
fails = 0
for i : range(rounds) {
    out = os.popen("output/bin/al " + chaos + " 2>&1")
    if out.contains("FAIL: allocation churn did not run") {
        fails += 1
        # The stuck counter snapshot is the fingerprint of the latch.
        marker = "counters={"
        p = out.find(marker)
        if p >= 0 {
            print("FAIL at run " + str(i + 1) + ": " + out.substr(p, out.len))
        } else {
            print("FAIL at run " + str(i + 1))
        }
    }
}
<: "single+stress fails=" + str(fails) + "/" + str(rounds)
if fails > 0 {
    <: "FAIL: churn starvation reproduces (issue #115 open)"
    exit(1)
}
<: "PASS: no churn starvation in " + str(rounds) + " runs"
