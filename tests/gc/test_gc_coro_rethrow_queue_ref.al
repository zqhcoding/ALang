#!al
# Regression guard (default GC, no threshold pins): the classify-rethrow
# path (a fault delivered to its observer by unwinding out of the drive
# loop) must not consume the readyQueue_ entry's ownership reference before
# the sweep pops the entry - the stale entry aliased a closed frame and
# corrupted the heap during later rotations. Companion of
# test_gc_coro_cancel_frame_churn.al, which pins AL_GC_THRESHOLD=1 and
# guards the nursery grace instead; this copy runs with default GC timing.
#
# Trigger shape (stdlib only): a function spawns a reader coroutine whose
# closure captures a shared instance; the coroutine parks on a
# channelSelect wait, is cancelled and joined, and the spawning frame
# returns. Three concurrent method coroutines (fast select poll, signal
# wait, timer + bus send) then run next to a main frame loop that drains a
# bus of instance events, dispatches them, churns instances carrying dict
# attrs + strings and writes to stdout. AL_GC_THRESHOLD=1 forces a GC on
# every allocation; AL_CO_SCHED_STRESS=on maximizes scheduling
# interleaving (both pinned by the .env sidecar).
#
# Observed (release binary, ~5 of 8 runs abort with SIGSEGV within the
# first second; the remaining runs complete cleanly - the corruption
# window is probabilistic). Two crash sites, one corruption class:
#
#   GcCollector::DrainMarkStack -> MarkProcessOne iterating a corrupted
#     Object::attrs FlatHashMap (VM::MnEnterSafepointIfRequested frame
#     above it in the backtrace)
#   SlabAllocator::Alloc <- GcNew<Object> <- IntrinsicChannelSelect
#     (corrupted slab freelist)
#
# Expected: the script completes with "PASS" on every run. Cancelling a
# parked coroutine and joining it must leave the heap consistent for the
# collector regardless of concurrent coroutine activity and allocation
# churn.

import signal

class Ev {
    name = "tick"
    payload = 0
    text = "t"
    attrs = void
}

class App2 {
    running = true
    evCh = void
    wake = void
    stall = void
    count = 0
    faults = []

    function InputLoop2() {
        while this.running {
            channelSelect([[this.stall, "recv"]], 20)
        }
        return void
    }

    function ResizeLoop2() {
        while this.running {
            signal.waitSignal("SIGWINCH", 1000)
        }
        return void
    }

    function TimerLoop2() {
        wake = this.wake
        while this.running {
            channelSelect([[wake, "recv"]], 50)
            ev = Ev()
            ev.payload = 1
            try {
                channelSelect([[this.evCh, "send", ev]], 0)
            } catch e {
                # bus full: the next pass re-posts
            }
        }
        return void
    }

    function Dispatch(ev) {
        this.count += 1
        this.faults.append(ev.payload)
        return void
    }
}

function runProbe(target) {
    done = channel(1)
    reader = co {
        while true {
            channelSelect([[target.stall, "recv"]], 30000)
        }
        done.send(1)
    }
    sel = channelSelect([[done, "recv"]], 300)
    if sel[0] != 0 {
        reader.cancel()
    }
    try {
        reader.wait(5000)
    } catch e {
        # the cancelled reader surfaces its fault here
    }
    return void
}

signal.enableSignals(["SIGWINCH"])
app2 = App2()
app2.evCh = channel(16)
app2.wake = channel(1)
app2.stall = channel(1)
# the reader closure captures the shared instance
runProbe(app2)

co app2.InputLoop2()
co app2.ResizeLoop2()
co app2.TimerLoop2()

# main frame loop: drain + dispatch + churn + bounded bus wait
big = "A".repeat(14336)
i = 0
while i < 4000 && app2.running {
    r = app2.evCh.tryRecv()
    if r[1] {
        app2.Dispatch(r[0])
    }
    j = 0
    while j < 50 {
        ev = Ev()
        ev.payload = j
        ev.text = "x".repeat(64)
        ev.attrs = {"a": j, "b": j + 1}
        j += 1
    }
    if i % 100 == 0 {
        <: big
    }
    i += 1
    try {
        channelSelect([[app2.evCh, "recv"]], 5)
    } catch e {
        # a closed bus would end the loop
    }
}
print(%"dispatched={app2.count}")
print("PASS test_gc_coro_rethrow_queue_ref")
