# registerExitHandler handlers must be able to read module-level variables.
#
# Bug: on GCC the computed-goto dispatch (do_hot_StoreLocal) inlined the
# StoreLocal fast path and bypassed InstStoreLocal, which is where module-root
# stores were mirrored into moduleVarsMirror_. Module-level stores therefore
# never reached the mirror, and exit handlers - which read module globals from
# that mirror after the main coroutine is cleaned up - failed with
# "undefined symbol" for every module-level variable.
#
# Observed before the fix (both normal and crash exits):
#   error: exit handler 'Finalize' raised: ... undefined symbol '_flag'
# Expected: handlers observe values stored at module level (StoreLocal hot
# path), via extern writes from a plain function (StoreGlobal) and via extern
# writes from a coroutine.
#
# The handler runs after main code returns, so validation happens in a child
# process: this script re-invokes itself with AL_EH_CHILD_MODE set and asserts
# on the child's combined stdout+stderr.

import os
import sys

# Module-level stores (StoreLocal on the module root frame) - the exact path
# that never reached the mirror before the fix.
_flag = false
_externFlag = 0
_coFlag = 0

function SetExtern(v) {
    extern _externFlag
    _externFlag = v
}

function SetCo(v) {
    extern _coFlag
    _coFlag = v
}

function ReportHandler() {
    # Reads module globals through moduleVarsMirror_ after main cleanup.
    <: %"handler-ok _flag={_flag} _externFlag={_externFlag} _coFlag={_coFlag}"
}

mode = os.getEnv("AL_EH_CHILD_MODE")

if mode == "normal" || mode == "crash" {
    registerExitHandler(ReportHandler)
    SetExtern(7)
    h = co SetCo(3)
    h.result
    _flag = true
    if mode == "crash" {
        # Unhandled runtime error: Run() must still run exit handlers and the
        # handler must still see the module variables.
        arr = [1, 2, 3]
        x = arr[9]
        <: "unreachable-after-crash"
    }
    <: "child-main-done"
    exit(0)
}

# ---- parent: spawn self in both modes and validate the child output ----
exe = sys.executable
self = sys.argv[0]

os.setEnv("AL_EH_CHILD_MODE", "normal")
outNormal = os.popen(%"{exe} {self} 2>&1", "r")
os.setEnv("AL_EH_CHILD_MODE", "crash")
outCrash = os.popen(%"{exe} {self} 2>&1", "r")
os.setEnv("AL_EH_CHILD_MODE", "")

expected = "handler-ok _flag=true _externFlag=7 _coFlag=3"

assert(outNormal.contains("child-main-done"), "normal child did not finish: " + outNormal)
assert(outNormal.contains(expected), "normal-exit handler output missing/incomplete: " + outNormal)
assert(!outNormal.contains("undefined symbol"), "normal exit: undefined symbol in handler: " + outNormal)
assert(!outNormal.contains("exit handler"), "normal exit: handler raised: " + outNormal)

assert(outCrash.contains("index out of bounds"), "crash child did not crash as expected: " + outCrash)
assert(outCrash.contains(expected), "crash-exit handler output missing/incomplete: " + outCrash)
assert(!outCrash.contains("undefined symbol"), "crash exit: undefined symbol in handler: " + outCrash)
assert(!outCrash.contains("exit handler"), "crash exit: handler raised: " + outCrash)

<: "test_exit_handler_module_vars: all assertions passed"
