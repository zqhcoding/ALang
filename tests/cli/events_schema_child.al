#!al
import fs
import sys
step = sys.argv[1]
out = sys.argv[2]
echoExe = sys.platform == "windows" ? "cmd.exe" : "/bin/echo"
if step == "deny" {
    try {
        fs.readFile(out + ".missing")
    } catch e : CapabilityError {
    }
} else if step == "fsbudget" {
    try {
        fs.writeFile(out, "abcdefghij")
    } catch e : BudgetExceededError {
    }
} else if step == "exit" {
    exit(3)
} else if step == "signal" {
    import signal
    try {
        # SIGINT is protected and waitable on every platform, so the refusal
        # here is the protected-name check, not a platform wait limitation.
        signal.enableSignals(["SIGINT"])
    } catch e : CapabilityError {
    }
} else if step == "process" {
    import os
    h = os.spawnProcess(echoExe, sys.platform == "windows" ? ["/c", "echo", "x"] : [])
    assert(h.wait() == 0, "echo failed")
} else if step == "denied" {
    import os
    try {
        os.spawnProcess(echoExe, sys.platform == "windows" ? ["/c", "echo", "x"] : [])
    } catch e : CapabilityError {
    }
}
