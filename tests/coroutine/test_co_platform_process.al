# Pin: dual-mode process operations inside coroutines, with platform-branched
# commands (cmd /c on Windows, POSIX shell otherwise). A spinner coroutine
# must progress while a sibling blocks in os.system (the dual-mode pump),
# and popen capture must deliver the child's bytes to the coroutine.
import os
import sys
import time

trueCmd = void
echoHello = void

if sys.platform == "windows" {
    trueCmd = "cmd /c exit 0"
    echoHello = "cmd /c echo hello_coro"
} else {
    trueCmd = "true"
    echoHello = "echo hello_coro"
}

progress = atomic(0)
function Spinner(g) {
    while g.get() == 0 {
        progress.add(1)
        yield
    }
    return progress.get()
}
gate = atomic(0)
sp = co Spinner(gate)

code = os.system(trueCmd)
assert(code == 0, "system in main exited 0")
gate.set(1)
assert(sp.wait(5000) > 0, "spinner progressed during main system()")

# system() inside a coroutine; another coro spins meanwhile
gate2 = atomic(0)
progress2 = atomic(0)
function SysWorker(cmd) {
    return os.system(cmd)
}
function Spinner2(g, p) {
    while g.get() == 0 {
        p.add(1)
        yield
    }
    return p.get()
}
sw = co SysWorker(trueCmd)
sp2 = co Spinner2(gate2, progress2)
assert(sw.wait(5000) == 0, "system in coro exited 0")
gate2.set(1)
assert(sp2.wait(5000) > 0, "coro progressed during sibling system()")

# popen capture inside a coroutine
function PopenWorker(cmd) {
    return os.popen(cmd, "r")
}
pw = co PopenWorker(echoHello)
out = pw.wait(5000)
assert(type(out).name == "str", "popen returns str: " + type(out).name)
assert(out.find("hello_coro") != -1, "popen captured child output: " + out)

<: "PASS win coro process"
