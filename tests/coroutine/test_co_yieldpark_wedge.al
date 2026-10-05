# Guard for the yield-park starvation wedge (see reviews/issues/):
# under accumulated scheduler state, a yield-parked coroutine that later
# becomes the target of a .result observation chain is sometimes never
# re-dispatched - the observer pumps the event loop forever while the
# parked coroutine stays stranded (watchdog: readyQueue non-empty, all
# workers idle). The full suite triggers it stochastically; this file
# replays the shared shape of the three victim tests (timer closures,
# chained result observation over yield-parked coroutines, select
# churn) in a bounded loop. When the wedge hits, this test hangs and
# the runner timeout turns it red; on a fixed runtime it completes and
# prints PASS.
import time

HEAP = []
fired = 0
function After(ms, fn) {
    HEAP.append({"at": time.monotonicMs() + ms, "fn": fn})
    return void
}
function TimerLoop() {
    extern fired
    while true {
        time.sleep(0.003)
        i = 0
        while i < len(HEAP) {
            t = HEAP[i]
            if time.monotonicMs() >= t["at"] {
                t["fn"]()
                fired = fired + 1
                HEAP.remove(t)
            }
            i += 1
        }
    }
}
co TimerLoop()

# ingredient 1 (timer_heap_closure): closures invoked from the timer pump
# after their creator returned, capturing this-aliases
class Armer {
    tag = ""
    function Arm(ms, rec) {
        me = this
        After(ms, function() {
            rec[0] = "P:" + me.tag
        })
        return void
    }
}

# ingredient 2 (result_mutual_cycle): deterministic observation chain over
# yield-parked coroutines: coro_i returns coro_{i-1}.result + 1
function Base() {
    yield
    return 100
}
function Chain(prev) {
    yield
    return prev.result + 1
}

# ingredient 3 (select_timeout_uaf): select with timeout churn
function SelectChurn(ch) {
    channelSelect([[ch, "recv"]], 5)
    return "sel"
}

churn = channel(1)
ROUNDS = 40
for r : range(ROUNDS) {
    # deterministic yield-park observation chain: 20 deep
    prev = co Base()
    chain = [prev]
    for i : range(19) {
        prev = co Chain(prev)
        chain.append(prev)
    }
    assert(prev.result == 119, "chain round " + str(r) + ": " + str(prev.result))

    recs = [[""], [""], [""]]
    arms = []
    for i : range(3) {
        a = Armer()
        a.tag = "r" + str(r) + "-" + str(i)
        arms.append(a)
        a.Arm(20 + i * 5, recs[i])
    }
    sel = co SelectChurn(churn)
    time.sleep(0.12)
    for i : range(3) {
        assert(recs[i][0] == "P:" + arms[i].tag,
            "timer closure round " + str(r) + " pos " + str(i) + ": [" + recs[i][0] + "]")
    }
    assert(sel.wait(2000) == "sel", "select churn round " + str(r))
}
assert(fired >= ROUNDS * 3, "timer closures all fired: " + str(fired))
<: "PASS: yield-park wedge guard completed without starvation"
