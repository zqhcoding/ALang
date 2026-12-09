#!al
# enableSignals is atomic: every name is resolved and gate-checked before
# any registry state moves, so a bad name mid-list fails the whole call and
# leaves nothing half-armed. The wait timer is a 32-bit millisecond
# countdown, so a timeout spelling above its range is refused instead of
# wrapping into an early wake.
import signal
import os
import sys

if sys.platform == "windows" {
    <: "SKIP: the signal-wait contracts are POSIX-signal shaped\n"
    exit(0)
}

# --- a bad name mid-list fails the call without enabling earlier entries ---
try {
    signal.enableSignals(["SIGWINCH", "BOGUS_NAME"])
    assert(false, "unknown name should throw ValueError")
} catch e : ValueError {
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}
# SIGWINCH was never enabled: a non-blocking wait refuses with "not enabled"
try {
    signal.waitSignal("SIGWINCH", 0)
    assert(false, "SIGWINCH must not be enabled after the failed call")
} catch e : ValueError {
    assert(e.message.contains("not enabled"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}

# --- a non-string element fails the same way, with nothing half-armed ---
try {
    signal.enableSignals(["SIGCONT", 42])
    assert(false, "non-string name should throw TypeError")
} catch e : TypeError {
} catch e {
    assert(false, "expected TypeError, got: " + type(e).name)
}
try {
    signal.waitSignal("SIGCONT", 0)
    assert(false, "SIGCONT must not be enabled after the failed call")
} catch e : ValueError {
    assert(e.message.contains("not enabled"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}

# --- a successful call enables, and disable restores the refusal ---
signal.enableSignals(["SIGCONT"])
signal.disableSignals(["SIGCONT"])
try {
    signal.waitSignal("SIGCONT", 0)
    assert(false, "disabled signal must refuse waits again")
} catch e : ValueError {
    assert(e.message.contains("not enabled"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}

# --- timeoutMs above the 32-bit timer range is a ValueError ---
signal.enableSignals(["SIGCONT"])
try {
    signal.waitSignal("SIGCONT", 4294967296)
    assert(false, "timeout above the 32-bit timer range should throw ValueError")
} catch e : ValueError {
    assert(e.message.contains("range"))
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}
signal.disableSignals(["SIGCONT"])

print("test_signal_enable_atomicity: PASS")
