#!al
# Safepoint barrier x upvalue-churn guard: short registered native-wait
# brackets (BeginNativeWait/EndNativeWait at the workers' loop tops) collide
# their End path with in-flight GC collection rounds while M:N workers create
# and release capturing closures at high rate. The End path must not resume
# mutating mid-round, and the upvalue reaper's unlink+delete walk must never
# observe a push racing it: pre-fix, a mid-round mutator's closure capture
# pushed the unsynchronized allUpvalues_ list while the round's reaper was
# deleting a dead head node, leaving a dangling nextAll that the next round
# double-freed (libmalloc "pointer being freed was not allocated" inside
# DrainOnlyRound's inlined reap walk - the 28h downstream terminal crash).
# Post-fix the child... this process itself must finish cleanly with exact
# closure-capture results, no watchdog dump, no barrier stall.
#
# Child envs (this test's .env):
#   AL_CO_MN=2 / AL_CO_MAXPROCS=4 - parallel M:N: workers drive the churn
#                                   coroutines while main churns allocations
#   AL_VM_WATCHDOG_TIMEOUT=2      - fast escalation on any barrier stall
#   AL_GC_THRESHOLD=200           - aggressive round cadence (rounds every
#                                   few ms collide the End paths)
#   AL_VM_STRAGGLER_SIM_MS=2      - short registered brackets
#   AL_VM_STRAGGLER_SIM_WAIT=1    - route the stall through the real
#                                   wait-point protocol (Begin/End)
#   AL_VM_STRAGGLER_SIM_COUNT=3000 - storm: thousands of End paths landing
#                                   mid-round

import os

# Churn budget adapts to stress scheduling: slices collapse ~100x, so the
# full budget would blow the stress round's per-test timeout.
rounds = 120
if os.getEnv("AL_CO_SCHED_STRESS") == "on" {
    rounds = 30
}

# Worker-side churn: each batch creates/releases hundreds of capturing
# closures. `base` is a frame local captured through the open-upvalue
# machinery (NewUpvalue push on this worker); reassigning `f` releases the
# previous closure, dropping its upvalue to refcount 0 - the dead-at-head
# shape the reaper deletes. Exact totals assert the capture semantics.
churnA = co {
    total = 0
    i = 0
    while i < rounds {
        j = 0
        while j < 400 {
            base = j * 2 + 1
            f = function(k) { return base + k }
            total += f(10)
            j += 1
        }
        yield
        i += 1
    }
    return total
}

# Second churn coroutine for cross-worker closure traffic.
churnB = co {
    total = 0
    i = 0
    while i < rounds {
        j = 0
        while j < 400 {
            seed = j
            g = function(k) { return seed - k }
            total += g(1)
            j += 1
        }
        yield
        i += 1
    }
    return total
}

# Main-side allocation churn keeps GC rounds firing back-to-back while the
# workers' bracket storms and closure churn run. Periodic yields keep the
# dispatch heartbeat fresh - the bracket storm alone can hold dispatch still
# for ~2s windows and the watchdog's preempt ladder must stay a recovery
# tool here, not an abort path.
buf = []
i = 0
while i < 600000 {
    buf.append(%"uvchurn-{i}")
    if buf.len > 2000 {
        buf = []
    }
    if i % 50000 == 0 {
        yield
    }
    i += 1
}

a = churnA.result
b = churnB.result

# Exact capture accounting: rounds * 400 iterations, base = 2j+1 (+10),
# seed = j (-1).
expectA = 0
expectB = 0
j = 0
while j < 400 {
    expectA += j * 2 + 11
    expectB += j - 1
    j += 1
}
assert(a == expectA * rounds, %"churnA capture total {a} != {expectA * rounds}")
assert(b == expectB * rounds, %"churnB capture total {b} != {expectB * rounds}")
assert(churnA.done && churnB.done, "churn coroutines not done")

<: "PASS test_co_safepoint_uvchurn"
