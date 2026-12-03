# Test: the watchdog holds the quiescent-pump abort while a coroutine is
# parked inside a native module. The child's only coroutine sits in the
# http serve loop: nothing runs on the VM and nothing is armed at pump
# entry (the poll kick timer arms after it), so without the native-park
# hold the quiescent-pump check killed the process after the timeout - a
# long-running server died 30 seconds in when launched without
# AL_VM_WATCHDOG=off. The child runs with AL_VM_WATCHDOG_TIMEOUT=2 and
# must still be alive after 5 seconds of VM silence; the parent then
# stops it.
#
# POSIX-only harness: the child is managed through os.spawn + os.kill,
# and os.kill is unsupported on Windows. The hold itself is
# platform-uniform C++.
import http
import os
import path
import sys
import time

if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_watchdog_native_park_survives"
} else {

bin = sys.executable
dir = path.dirName(sys.argv[0])

os.setEnv("AL_VM_WATCHDOG", "on")
os.setEnv("AL_VM_WATCHDOG_TIMEOUT", "2")

port = 19900 + (os.pid() % 100)
p = os.spawn([bin, dir + "/wd_native_park_serve.al", str(port)])

# The child must reach serving: its only coroutine parks in the native
# serve loop right after bind. Each probe also proves the handler path
# works; the survival window below starts after the last probe, so the
# child sees 5 seconds with no VM activity at all.
served = false
deadline = time.monotonicMs() + 8000
while time.monotonicMs() < deadline {
    try {
        resp = http.get("http://127.0.0.1:" + str(port) + "/")
        if resp.status == 200 {
            served = true
            break
        }
    } catch e {
        # connection refused until the child binds; keep polling
    }
    time.sleep(0.2)
}
assert(served, "child serve process never came up on port " + str(port))

# Survival window: 5 seconds of VM silence in the child, 2.5x the
# watchdog timeout. An exit here is the quiescent-pump false alarm this
# guard exists for.
deadline = time.monotonicMs() + 5000
while time.monotonicMs() < deadline {
    assert(!p.exited(), "native-parked serve process was killed by the watchdog (quiescent-pump false alarm)")
    time.sleep(0.5)
}

# Cleanup: stop the child and reap it.
os.kill(p.pid(), 9)
deadline = time.monotonicMs() + 5000
while !p.exited() {
    if time.monotonicMs() > deadline {
        assert(false, "killed child did not exit in time")
    }
    time.sleep(0.1)
}

<: "PASS: native-parked serve survives the watchdog timeout"
}
