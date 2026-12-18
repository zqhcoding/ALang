# Main's frame must stay readable through the exit-handler window.
#
# exit(0) (or an uncaught fault) finishes the main coroutine - FinishCoro
# consumes the queue ownership, which was main's last refcount unit - and
# then runs the registered exit handlers. Every handler slice resolves the
# module-var sync partner through mainCoro_, so with main's frame already
# freed the handler's first slice read freed memory: ASan builds died with
# use-after-poison in RunCoroSlice, release builds saw the handler execution
# cut short (the handler's output missing).
#
# The fix holds an exit-handler window anchor on main's frame, released after
# RunExitHandlers on every exit path. The guard runs a self-child (the
# handler executes after main code completes, so validation must read the
# child's combined output) in both exit shapes and asserts the handler ran to
# completion: it reads module-level variables (the mirror the handler frame
# is built from) and completes its own slice.
#
# Note: starting coroutines inside an exit handler is out of scope here -
# workers are shut down before the handler window, and a spawn in that window
# walks a dismantled scheduler (a separate concern from frame lifetime).

import os
import sys

_flag = false
_count = 0

function ReportHandler() {
    # Reads module globals through moduleVarsMirror_ after main cleanup; the
    # handler's own slices resolve the sync partner through mainCoro_ - the
    # exact read that dereferenced the freed main frame before the fix.
    extern _count
    _flag = true
    _count = _count + 1
    <: %"exit-frame-ok _flag={_flag} _count={_count}"
}

mode = os.getEnv("AL_EH_CHILD_MODE")

if mode == "normal" {
    registerExitHandler(ReportHandler)
    <: "child-main-done"
    exit(0)
}

if mode == "fault" {
    registerExitHandler(ReportHandler)
    arr = [1, 2, 3]
    x = arr[9]
    <: "unreachable-after-fault"
}

# ---- parent: spawn self in both modes and validate the child output ----
exe = sys.executable
self = sys.argv[0]

os.setEnv("AL_EH_CHILD_MODE", "normal")
outNormal = os.popen(%"{exe} {self} 2>&1", "r")
os.setEnv("AL_EH_CHILD_MODE", "fault")
outFault = os.popen(%"{exe} {self} 2>&1", "r")
os.setEnv("AL_EH_CHILD_MODE", "")

assert(outNormal.contains("child-main-done"), "normal child did not finish: " + outNormal)
assert(outNormal.contains("exit-frame-ok _flag=true _count=1"),
       "normal exit: handler output missing or module vars unreadable: " + outNormal)
assert(!outNormal.contains("exit handler"), "normal exit: handler raised: " + outNormal)

assert(outFault.contains("index out of bounds"), "fault child did not fault as expected: " + outFault)
assert(outFault.contains("exit-frame-ok _flag=true _count=1"),
       "fault exit: handler output missing or module vars unreadable: " + outFault)
assert(!outFault.contains("exit handler"), "fault exit: handler raised: " + outFault)

<: "test_exit_handler_frame_window: all assertions passed"
