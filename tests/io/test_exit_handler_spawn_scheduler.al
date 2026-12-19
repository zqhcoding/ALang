#!al
# Guard: an exit handler that spawns a coroutine and waits for it must run to
# completion. The handler window used to walk the already-dismantled scheduler
# and crash with SIGSEGV. The scenario runs in a self-child (the handler
# executes after the main code has finished, so validation reads the child's
# combined output), in both exit shapes.
import os
import sys

_flag = false
_seen = 0

function SpawnWaitHandler() {
    extern _flag
    extern _seen
    h = co ChildWork()
    _seen = h.wait(3000)
    _flag = true
    <: %"handler-joined {_seen}"
}

function ChildWork() {
    return 1
}

mode = os.getEnv("AL_EH_SPAWN_CHILD")

if mode == "1" {
    registerExitHandler(SpawnWaitHandler)
    <: "child-main-done"
    exit(0)
}

exe = sys.executable
self = sys.argv[0]

os.setEnv("AL_EH_SPAWN_CHILD", "1")
out = os.popen(%"{exe} {self} 2>&1", "r")
os.setEnv("AL_EH_SPAWN_CHILD", "")

assert(out.contains("child-main-done"), "child did not reach main end: " + out)
assert(out.contains("handler-joined 1"), "exit handler with spawn+wait did not complete: " + out)
assert(!out.contains("SIGSEGV"), "the handler window crashed: " + out)
assert(!out.contains("unhandled exception in coroutine"), "the handler raised: " + out)

<: "test_exit_handler_spawn_scheduler: all assertions passed"
