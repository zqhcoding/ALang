#!al
# Debug event timing: breakpoints and steps fire once per LINE TRANSITION
# in the triggering frame, not once per instruction. A breakpoint on a line
# whose statements call functions must not re-fire when the callees return
# to the same line, and a breakpoint on a same-line loop body fires once for
# the loop's entry, not once per iteration. A debug hook that throws lets
# the exception propagate to the program at the breakpoint site.
import debug
import sys

count = 0
seenLines = []
function OnDebug(eventType, filename, lineno) {
    extern count
    extern seenLines
    count = count + 1
    seenLines.append(str(lineno))
    debug.continueExec()
}
debug.setHook(OnDebug)

# Breakpoint on a line with three function calls: one event, not four.
debug.breakPoint(sys.argv[0], 25)  # the call line below
function helper(v) { return v * 2 }
line36 = helper(helper(1)) + helper(2)
assert(count == 1, "breakpoint on a call line fires once, got " + str(count))
assert(seenLines[0] == "25")

# Same-line loop: one event for the loop line's entry, none per iteration.
count = 0
seenLines = []
debug.breakPoint(sys.argv[0], 34)  # the same-line loop below
total = 0
for x : range(1000) { total = total + x }
assert(total == 499500)
assert(count == 1, "same-line loop fires once for the line entry, got " + str(count))
assert(seenLines[0] == "34")

debug.clearAllBreakPoints()
print("test_debug_line_gate: PASS")
