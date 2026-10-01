# Repro driver for the yield-park freeze release double-run abort (issue
# #114): the freeze valve / blocked-pump release path races the observer
# dispatch and trips the double-run guard (SIGABRT) on ~12% of runs in
# default parallel mode. Loops the wedge-shape repro N times as child
# processes and counts abort exits. The red-team fix must drive the hit
# count to zero across all three modes.
#
# Run from the repo root: output/bin/al tests/coroutine/scheduler_probes/probe_double_run_hunt.al [mode]
# mode: parallel (default) | single | stress | single+stress
import os
import sys
import time

mode = "parallel"
args = sys.argv
if args.len > 1 {
    mode = args[1]
}

envs = []
if mode == "single" {
    envs = ["AL_CO_MAXPROCS=1"]
} else if mode == "stress" {
    envs = ["AL_CO_SCHED_STRESS=on"]
} else if mode == "single+stress" {
    envs = ["AL_CO_MAXPROCS=1", "AL_CO_SCHED_STRESS=on"]
}
for e : envs {
    kv = e.split("=")
    os.setEnv(kv[0], kv[1])
}

# The wedge-shape guard doubles as the abort seed: yield-park observation
# chains + timer closures + select churn. A SIGABRT (rc 134) is a hit.
repro = "tests/coroutine/test_co_yieldpark_wedge_repro.al"
rounds = 40
hits = 0
start = time.monotonicMs()
for i : range(rounds) {
    out = os.popen("output/bin/al " + repro + " 2>&1")
    # popen does not surface the exit code: detect the abort signature.
    if out.contains("double-run detected") || out.contains("[ABORT]") {
        hits += 1
        print("HIT at run " + str(i + 1))
    }
}
elapsed = time.monotonicMs() - start
<: "mode=" + mode + " hits=" + str(hits) + "/" + str(rounds) + " (" + str(elapsed) + "ms)"
if hits > 0 {
    <: "FAIL: double-run abort reproduces (issue #114 open)"
    exit(1)
}
<: "PASS: no double-run abort in " + str(rounds) + " runs"
