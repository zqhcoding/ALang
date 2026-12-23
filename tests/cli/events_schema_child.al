#!al
import fs
import sys
step = sys.argv[1]
out = sys.argv[2]
if step == "deny" {
    try {
        fs.readFile("/tmp/alang_event_schema_missing_file")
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
        signal.enableSignals(["SIGTERM"])
    } catch e : CapabilityError {
    }
} else if step == "process" {
    import os
    h = os.spawnProcess("/bin/echo", [])
    assert(h.wait() == 0, "echo failed")
} else if step == "denied" {
    import os
    try {
        os.spawnProcess("/bin/echo", [])
    } catch e : CapabilityError {
    }
}
