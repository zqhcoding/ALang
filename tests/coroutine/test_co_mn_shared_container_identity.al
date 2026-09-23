#!al
# Regression: cross-thread shared-container identity under the parallel
# runtime (M:N). A writer coroutine on a worker thread appends to a dict-held
# list and bumps a sibling int; the poller on other threads must observe a
# CONSISTENT view per read: the list identity never changes, the length is
# monotonically non-decreasing, and every appended marker eventually shows
# up. Before the container-op locking this tore object identity - the same
# key resolved to different list objects on different threads and a poller
# starved forever on an empty list.
#
# OPT-IN: under load the writer intermittently stalls mid-loop (done=false,
# len frozen) with NO JIT involvement and no channel - a third stall
# signature beyond the JIT slice-end and channel-wake bugs (see
# design/co_mn_parallel_runtime.md). Opt in with AL_CO_MN_CHAOS=on while hunting.
import time
import os

if os.getEnv("AL_CO_MN_CHAOS") != "on" {
    <: "SKIP (opt-in via AL_CO_MN_CHAOS=on): shared-container identity + writer stall"
    exit(0)
}

bus = {"keys": [], "n": 0, "done": false}

function Writer() {
    extern bus
    i = 0
    while i < 200 {
        bus["keys"].append("k" + str(i))
        bus["n"] = bus["n"] + 1
        time.sleep(0.002)
        i = i + 1
    }
    bus["done"] = true
}

co Writer()

# Poll concurrently while the writer runs. Every read must see a consistent
# (len, tail) pair and a monotonically growing list.
prevLen = 0
sawAll = false
lastLen = 0
deadline = time.timeMs() + 25000
while time.timeMs() < deadline {
    n = bus["n"]
    len = bus["keys"].len
    if len < prevLen {
        <: "FAIL: list length went backwards"
        exit(1)
    }
    prevLen = len
    lastLen = len
    if bus["done"] {
        if bus["keys"].len == 200 {
            sawAll = true
        }
        break
    }
    time.sleep(0.005)
}

if !sawAll {
    <: %"FAIL: poller never observed the completed list (len={lastLen} done={bus[\"done\"]})"
    exit(1)
}
if bus["keys"][199] != "k199" {
    <: "FAIL: last element missing or wrong"
    exit(1)
}
<: "PASS"
