#!al
# Coroutine scheduling fairness (spec 13.3): a compute-heavy coroutine must
# interleave with a sibling through the cooperative round-robin slices; the
# sibling completes while the hot loop is still running.
#
# The hot loop lives at module level, which the trace recorder never traces
# (module-frame loop gate), so this contract holds in both JIT and
# interpreter modes (a .jitoff equivalence run is attached).
unitStr = "x"
hotCount = 0
# Each iteration calls the len() intrinsic, which the trace recorder aborts
# on, so the loop always runs through interpreter slices in every mode.
function HotSpin(n) {
    extern hotCount
    i = 0
    while i < n {
        i = i + len(unitStr)
    }
    hotCount = i
    return i
}

ticker = 0
function Tick() {
    extern ticker
    for t : range(50) {
        ticker = ticker + 1
        yield
    }
    return ticker
}

c1 = co HotSpin(3000000)
c2 = co Tick()
r2 = c2.result
assert(r2 == 50, "sibling must complete its 50 yields, got: " + str(r2))
assert(ticker == 50, "ticker global must be 50, got: " + str(ticker))
assert(c1.done == false, "hot loop must still be running when the sibling finished")
r1 = c1.result
assert(r1 == 3000000, "hot loop result must be exact after interleaved slices, got: " + str(r1))
assert(hotCount == 3000000, "shared write from the hot coroutine must survive, got: " + str(hotCount))
<: "PASS: hot coroutine interleaves with sibling through scheduler slices"
