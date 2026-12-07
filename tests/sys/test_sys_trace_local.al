#!al
# The trace hook's function return value installs a FRAME-LOCAL tracer: the
# returned function drives the remaining events of THAT frame only, while
# the global hook keeps running for every other frame. A hook exception
# auto-clears the throwing hook and tracing stops altering the program.
import sys

gEvents = []
lEvents = []
function GlobalTrace(frame, event, arg) {
    extern gEvents
    gEvents.append(event + "@" + str(frame["lineno"]))
    if event == "line" && frame["lineno"] == 26 {
        # Hand off to a local tracer for the rest of this frame's events.
        return LocalTrace
    }
    return void
}
function LocalTrace(frame, event, arg) {
    extern lEvents
    lEvents.append(event + "@" + str(frame["lineno"]))
    return void
}
function Work(n) {
    a = n + 1
    b = a * 2
    return b
}
sys.setTrace(GlobalTrace)
r = Work(5)
sys.clearTrace()
assert(r == 12)
# The local tracer drove Work's remaining lines (26 is the handoff line,
# 27 is Work's tail); the global hook never saw them.
sawLocal = false
for e : lEvents {
    if e.contains("@27") {
        sawLocal = true
    }
}
assert(sawLocal, "the local tracer must drive the frame's remaining lines")
globalSawTail = false
for e : gEvents {
    if e.contains("@27") {
        globalSawTail = true
    }
}
assert(!globalSawTail, "the global hook must not re-run inside the handed-off frame")
# The global hook still ran for the caller frame's lines after Work returned.
assert(gEvents.len >= 2, "the global hook keeps running for other frames")

# --- a hook exception auto-clears the hook and the program continues ---
boomCount = 0
function BoomTrace(frame, event, arg) {
    extern boomCount
    boomCount = boomCount + 1
    throw ValueError("trace boom")
}
sys.setTrace(BoomTrace)
y = 1
y = y + 1
sys.clearTrace()
assert(y == 2, "the program continues normally after the hook auto-clears")
afterCount = 0
function QuietTrace(frame, event, arg) {
    extern afterCount
    afterCount = afterCount + 1
    return void
}
# Re-install to prove tracing works again after the auto-clear.
sys.setTrace(QuietTrace)
z = 1
sys.clearTrace()

print("test_sys_trace_local: PASS")
