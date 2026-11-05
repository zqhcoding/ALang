# Minimal repro: heap-use-after-free in lang::vm::ChannelSelectTimerCb
# (vm.cc:3824) when a channelSelect timeout timer fires while the select
# intrinsic has freed and reallocated its registration state
# (IntrinsicChannelSelect vm.cc:4383 free / vm.cc:4386 alloc, observed
# racing on a VM worker thread).
#
# Trigger shape (stdlib only, no external modules): several concurrent
# channelSelect loops with short timeouts (frame loop with heavy
# allocation churn between selects, timer loop, fast poll loop) over
# shared bounded channels while sender coroutines flood them. This is
# the wait/notify pattern any event-driven app runs.
#
# Observed (ASAN-instrumented VM): process aborts with
#   ERROR: AddressSanitizer: heap-use-after-free ... READ of size 8
#     #0 lang::vm::ChannelSelectTimerCb(void*, int, unsigned int) vm.cc:3824
#   freed by thread T<N>:
#     #1 lang::vm::VM::IntrinsicChannelSelect(...) vm.cc:4383
# The abort is timing-dependent; two crashes out of three runs of this
# script (crashes at ~2s and ~42s).
#
# Iteration counts fit the test runner's 30s per-test budget (a longer run
# only widens the stress window; the trigger shape is the concurrency mix,
# not the duration).
#
# Expected: the script completes with the stats line and "PASS" on every
# run -- timeout timers and channel wakes must never touch freed select
# state, regardless of scheduling pressure.
#
# History: introduced 2026-10-01 for the ChannelSelectTimerCb UAF family;
# on 2026-11-03 it exposed a second defect (issue_256): the select park's
# register-window deadline check truncated a sub-millisecond remainder to
# 0ms and returned an instant timeout, so 1ms-timeout select loops
# busy-spun through their whole iteration budget without parking, consumers
# exited early, and a flood sender wedged forever on the full channel
# (standalone 5/5, 30s quiescent-pump watchdog abort). Fixed by exact
# sub-millisecond expiry plus ceil-rounded timer arming; green on every run
# since (standalone 5/5, stats polls == flood count).

import time
import os

# The repro targets the parallel worker-thread race (the UAF was observed
# on a VM worker); the single-worker runtime's 1ms-timeout select poll
# costs a full pump round per cycle, which no full-size iteration count
# fits in the runner budget. Skip there per the platform-guard convention
# - single-worker select churn keeps its dedicated coverage in the scaled
# companion test.
singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"
if singleWorker {
    <: "SKIP (parallel-only): the repro needs worker-thread racing"
    exit(0)
}
# Iteration counts fit the test runner's 30s per-test budget on every host
# (a longer run only widens the stress window; the trigger shape is the
# concurrency mix, not the duration). Timeout parks cost their deadline for
# real since the register-window fix (issue_256), and the Windows host
# resolves 1ms timers at ~15.6ms granularity (issue_263) - so pollN keeps
# margin above the flood volume (the poll loop must outlive the producer)
# while the empty-poll tail stays inside the budget on the slow host.

import time
import os

# The repro targets the parallel worker-thread race (the UAF was observed
# on a VM worker); the single-worker runtime's 1ms-timeout select poll
# costs a full pump round per cycle, which no full-size iteration count
# fits in the runner budget. Skip there per the platform-guard convention
# - single-worker select churn keeps its dedicated coverage in the scaled
# companion test.
singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"
if singleWorker {
    <: "SKIP (parallel-only): the repro needs worker-thread racing"
    exit(0)
}
pollN = 2500
frameN = 200
floodN = 4000
flood2N = 2000
timerN = 400

busA = channel(64)
busB = channel(64)
wake = channel(1)
stats = {"events": 0, "timerWakes": 0, "timerTos": 0, "polls": 0}

function Flood(ch, n) {
    i = 0
    while i < n {
        ch.send({"kind": "key", "seq": i})
        i += 1
    }
    return n
}

function TimerLoop(n) {
    i = 0
    while i < n {
        r = channelSelect([[wake, "recv"]], 20)
        if r[0] == 0 {
            stats["timerWakes"] += 1
        } else {
            stats["timerTos"] += 1
        }
        i += 1
    }
    return n
}

function PollLoop(ch, n) {
    i = 0
    while i < n {
        r = channelSelect([[ch, "recv"]], 1)
        if r[0] == 0 {
            stats["polls"] += 1
        }
        i += 1
    }
    return n
}

function HeavySlice() {
    # Tens of ms of allocation churn, the shape of a render pass under
    # the ASAN VM: the main coroutine stays busy while timers expire.
    acc = []
    i = 0
    while i < 400 {
        acc.append(%"row-{i}-xxxxxxxxxxxxxxxxxxxx")
        i += 1
    }
    return acc.join("|").len
}

function FrameLoop(n) {
    i = 0
    while i < n {
        HeavySlice()
        deadline = time.monotonicMs() + 66
        while time.monotonicMs() < deadline {
            r = channelSelect([[busA, "recv"]], 5)
            if r[0] == 0 {
                stats["events"] += 1
            } else {
                break
            }
        }
        r2 = channelSelect([[busB, "recv"]], 10)
        i += 1
    }
    return n
}

f1 = co Flood(busA, floodN)
f2 = co Flood(busB, flood2N)
tmr = co TimerLoop(timerN)
pol = co PollLoop(busB, pollN)
frames = co FrameLoop(frameN)

fc = frames.wait(120000)
f1.wait(120000)
f2.wait(120000)
pol.wait(120000)
tc = tmr.wait(120000)
println("frames=" + str(fc) + " timers=" + str(tc) + " stats " + str(stats))
<: "PASS channelSelect timeout UAF repro"
