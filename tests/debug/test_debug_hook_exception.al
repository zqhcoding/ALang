#!al
# A debug hook exception propagates to the program at the breakpoint site:
# the hook failure surfaces as an uncaught ValueError instead of being
# swallowed (a swallowed hook error would silently resume execution and
# hide the debugger fault).
import debug
import sys

function OnDebug(eventType, filename, lineno) {
    debug.continueExec()
    throw ValueError("hook boom")
}
debug.setHook(OnDebug)
debug.breakPoint(sys.argv[0], 14)
x = 1
print("unreachable after hook failure")
