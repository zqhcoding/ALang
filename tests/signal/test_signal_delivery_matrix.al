#!al
# Guard: signal delivery contracts. Enabling a signal installs the module
# handler so self-delivery no longer terminates the process and the pending
# flag is consumed by waitSignal; the delivery matrix covers SIGTERM, SIGINT,
# SIGQUIT, SIGALRM, and SIGCONT self-delivery round-trips; the maximum 32-bit
# timeout value is accepted and returns immediately when a delivery is
# already pending; a float timeout is a TypeError; and empty-list and
# never-enabled disable calls are silent no-ops.
import signal
import os
import time
import sys

failures = ""

if sys.platform == "windows" {
    <: "test_signal_delivery_matrix: PASS (posix-only delivery matrix)"
    exit(0)
}

# Arm 1: the delivery matrix - enable, self-deliver, wait consumes.
for name : ["SIGTERM", "SIGINT", "SIGQUIT", "SIGALRM", "SIGCONT"] {
    signal.enableSignals([name])
    num = signal.number(name)
    delivered = false
    try {
        os.kill(os.pid(), num)
        deadline = time.timeMs() + 5000
        while time.timeMs() < deadline {
            if signal.waitSignal(name, 200) {
                delivered = true
                break
            }
        }
    } catch e {
        failures += name + " round-trip threw: " + str(e) + "; "
    }
    if !delivered {
        failures += name + " self-delivery must satisfy waitSignal; "
    }
    signal.disableSignals([name])
}

# Arm 2: enabling suppresses the default termination for SIGTERM.
signal.enableSignals(["SIGTERM"])
os.kill(os.pid(), signal.number("SIGTERM"))
time.sleep(0.15)
alive = true
try {
    signal.waitSignal("SIGTERM", 2000)
} catch e {
    alive = false
}
if !alive {
    failures += "a pending SIGTERM must be waitable, not fatal; "
}
signal.disableSignals(["SIGTERM"])

# Arm 3: the maximum 32-bit timeout is accepted (fast path with pending).
signal.enableSignals(["SIGALRM"])
os.kill(os.pid(), signal.number("SIGALRM"))
time.sleep(0.15)
got = false
try {
    got = signal.waitSignal("SIGALRM", 4294967295)
} catch e {
    failures += "max timeout must be accepted; threw: " + str(e) + "; "
}
if !got {
    failures += "a pending delivery must satisfy the max-timeout wait; "
}
signal.disableSignals(["SIGALRM"])

# Arm 4: a float timeout is a TypeError.
signal.enableSignals(["SIGCONT"])
raised = false
try {
    signal.waitSignal("SIGCONT", 100.5)
} catch e : TypeError {
    raised = true
}
if !raised {
    failures += "a float timeout must raise TypeError; "
}
signal.disableSignals(["SIGCONT"])

# Arm 5: empty-list and never-enabled disable are silent no-ops.
signal.enableSignals([])
signal.disableSignals([])
signal.disableSignals(["SIGPIPE"])

assert(failures == "", failures)
<: "test_signal_delivery_matrix: PASS"
