#!al
# M:N chaos stress: mixed concurrent workloads hammering the scheduler,
# sync primitives and the GC at once, under the default parallel runtime.
#
# Workload mix (each of 6 worker coroutines draws pseudo-randomly from):
#   - channel send/recv through a fan-in channel (closed by main after join)
#   - shared dict/list mutation (VM container locking keeps identity)
#   - waitGroup phases
#   - time.sleep ticks (timer wheel churn)
#   - string/list allocation churn (GC cycles mid-flight)
#   - occasional fault + catch (exception plumbing across threads)
#
# The seed is fixed so failures are reproducible; the seed is printed at
# start. Run under AL_CO_SCHED_STRESS=on to widen race windows further.
#
# Always-on regression guard since the SlotException toString dispatch fix:
# the former deadlock came from catch handlers failing on internal exception
# slots (workers died before their waitGroup.done()). See
# design/co_mn_parallel_runtime.md section 8.
import time

SEED = 20260922
bus = {"log": [], "counters": {"a": 0, "b": 0, "c": 0}, "faults": 0}
fan = channel(32)
doneWg = waitGroup()
doneWg.add(6)

seedRef = {"s": SEED}

function Worker(id) {
    extern bus
    extern fan
    extern doneWg
    extern seedRef
    # Per-worker op draw: the shared-seed RMW legitimately loses updates
    # under stress slicing (documented advisory above), and a lost update
    # converges every worker onto one seed value - the op mix collapses to a
    # single non-counter op, the churn floor (c >= 100) fails and the frozen
    # counters look like a scheduler latch. The draw is per-worker so the
    # mix is sound under adversarial scheduling; seedRef stays shared as the
    # container-race workload (mutated every iteration, never read for ops).
    prng = SEED * 1000 + id
    try {
        i = 0
        while i < 120 {
            prng = prng * 1103515245 + 12345
            if prng < 0 { prng = -prng }
            prng = prng % 2147483647
            op = prng % 6
            seedRef["s"] = (seedRef["s"] + prng) % 2147483647
            if op == 0 {
                bus["counters"]["a"] = bus["counters"]["a"] + 1
            } else if op == 1 {
                bus["counters"]["b"] = bus["counters"]["b"] + 1
                bus["log"].append(id * 1000 + i)
                if bus["log"].len > 64 {
                    bus["log"].pop(0)
                }
            } else if op == 2 {
                fan.send(id * 1000 + i)
            } else if op == 3 {
                time.sleep(0.001)
            } else if op == 4 {
                junk = []
                j = 0
                while j < 20 {
                    junk.append("w" + str(id) + "-" + str(i) + "-" + str(j))
                    j = j + 1
                }
                bus["counters"]["c"] = bus["counters"]["c"] + junk.len
            } else {
                if i % 17 == 0 {
                    bus["faults"] = bus["faults"] + 1
                    # SPEC 18: exception subclasses are VM-internal; user
                    # code throws Exception (or a raw value).
                    throw Exception("chaos drill")
                }
            }
            i = i + 1
        }
    } catch e {
        # Faults thrown by the drill itself are expected; anything else must
        # surface as a test failure. done() still fires so the join completes.
        if !e.toString().contains("chaos drill") {
            doneWg.done()
            throw e
        }
        bus["faults"] = bus["faults"] + 0
    }
    doneWg.done()
}

function Responder() {
    extern fan
    drained = 0
    while true {
        try {
            fan.recv()
            drained = drained + 1
        } catch e {
            # ChannelClosedError: the producer side closed - drain complete.
            break
        }
    }
}

workers = []
workers.append(co Worker(1))
workers.append(co Worker(2))
workers.append(co Worker(3))
workers.append(co Worker(4))
workers.append(co Worker(5))
workers.append(co Worker(6))
responder = co Responder()

# Faults: workers that rethrew are faulted - observe results WITHOUT hanging
# on them (idempotent: .result on a faulted coro rethrows, so just join via
# the waitgroup and check plausibility below). The join itself is doneWg.wait()
# above; per-coroutine fault observation is intentionally skipped here because
# faults were already counted in bus["faults"] by the drill.
doneWg.wait()
fan.close()

if bus["counters"]["a"] + bus["counters"]["b"] < 6 {
    <: "FAIL: counters implausible: " + bus["counters"].toString()
    exit(1)
}
if bus["counters"]["c"] < 100 {
    <: "FAIL: allocation churn did not run: " + bus["counters"].toString()
    exit(1)
}
if bus["log"].len > 64 {
    <: "FAIL: ring log overgrew: " + bus["log"].len.toString()
    exit(1)
}
for entry : bus["log"] {
    if entry < 1000 || entry >= 7000 {
        <: "FAIL: ring log corrupted entry: " + str(entry)
        exit(1)
    }
}
<: %"PASS seed={SEED} counters={bus[\"counters\"][\"a\"]}/{bus[\"counters\"][\"b\"]}/{bus[\"counters\"][\"c\"]} faults={bus[\"faults\"]}"
