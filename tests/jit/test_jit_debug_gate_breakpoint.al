#!al
# Guard: breakpoints and step hooks must fire inside hot loops. Compiled
# traces bypass CheckDebugBreak entirely (it fires per instruction in the
# interpreter only), so a debugger attaching to a loop that already traced
# never saw its breakpoint line again, and loops could still compile while
# a debug session was active.
# Phase 1 runs the hot loop without debug so it compiles. Phase 2 attaches
# a breakpoint on the loop body line and re-runs the same loop: the attach
# must evict the compiled trace and the debug gate must keep the loop
# interpreted, so the hook fires once per iteration (3000 hits).
import debug
import sys

file0 = sys.argv[0]
# The breakpoint line is `total = total + i` inside work() below.
bpLine = 32

class Tally {
    hits = 0
}
ctx = Tally()

function hook(event, file1, lineno) {
    ctx.hits = ctx.hits + 1
    debug.continueExec()
}

function work(n) {
    total = 0
    i = 0
    while i < n {
        total = total + i
        i += 1
    }
    return total
}

# Phase 1: no debug surface active; the loop may compile and run compiled.
r1 = work(3000)
assert(r1 == 4498500, %"phase 1 total {r1}, want 4498500")

# Phase 2: attach the hook and a breakpoint inside the loop body.
debug.setHook(hook)
debug.breakPoint(file0, bpLine)
r2 = work(3000)
debug.clearAllBreakPoints()
assert(r2 == 4498500, %"phase 2 total {r2}, want 4498500")
# One hit per iteration: the compiled-trace bypass would leave the count at
# whatever the attach happened to catch (phase 1 already compiled the loop).
assert(ctx.hits == 3000, %"breakpoint hits {ctx.hits}, want 3000")

<: "PASS: jit debug gate keeps breakpointed loops interpreted"
