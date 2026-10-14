# Test signal module: enableSignals / disableSignals + error cases (SPEC 12.3.13)
# Enable/probe/disable mechanics run on both platforms; the signal names are
# platform-conditional because Windows has no user signals - there the two
# waitable console signals (SIGINT/SIGBREAK) stand in for SIGUSR1/SIGUSR2.
import signal
import sys

a = "SIGUSR1"
b = "SIGUSR2"
bare = "HUP"
canon = "SIGHUP"
if sys.platform == "windows" {
    a = "SIGINT"
    b = "SIGBREAK"
    bare = "BREAK"
    canon = "SIGBREAK"
}

# enableSignals accepts a list; enabling is a union of all listed signals
signal.enableSignals([a])
signal.enableSignals([b, "SIGWINCH"])

# A freshly enabled signal has nothing pending: non-blocking probe -> false
assert(signal.waitSignal(a, 0) == false)
assert(signal.waitSignal(b, 0) == false)
assert(signal.waitSignal("SIGWINCH", 0) == false)

# Wait on a never-enabled signal -> ValueError
try {
    signal.waitSignal("SIGTERM", 0)
    assert(false)
} catch e {
    assert(true)
}

# After disableSignals, Wait errors again (not enabled)
signal.disableSignals([a])
try {
    signal.waitSignal(a, 0)
    assert(false)
} catch e {
    assert(true)
}

# Re-enable works after disable
signal.enableSignals([a])
assert(signal.waitSignal(a, 0) == false)

# Unknown signal name -> ValueError
try {
    signal.enableSignals(["SIGBOGUS"])
    assert(false)
} catch e {
    assert(true)
}
try {
    signal.waitSignal("SIGBOGUS", 100)
    assert(false)
} catch e {
    assert(true)
}
try {
    signal.disableSignals(["SIGBOGUS"])
    assert(false)
} catch e {
    assert(true)
}

# Non-waitable signals -> ValueError: SIGKILL/SIGSTOP (uncatchable) and the
# synchronous crash class
try {
    signal.enableSignals(["SIGKILL"])
    assert(false)
} catch e {
    assert(true)
}
try {
    signal.enableSignals(["SIGSTOP"])
    assert(false)
} catch e {
    assert(true)
}
try {
    signal.enableSignals(["SIGSEGV"])
    assert(false)
} catch e {
    assert(true)
}
try {
    signal.waitSignal("SIGABRT", 100)
    assert(false)
} catch e {
    assert(true)
}

# Runtime-reserved SIGURG (POSIX): the VM's own preemption/safepoint signal is
# permanently pending in user space, so enabling or waiting on it is refused
# (the stale-pending shape: waitSignal(nm, 0) right after enableSignals would
# otherwise report a phantom pending signal)
if sys.platform != "windows" {
    try {
        signal.enableSignals(["SIGURG"])
        assert(false)
    } catch e {
        assert(true)
    }
    try {
        signal.waitSignal("SIGURG", 0)
        assert(false)
    } catch e {
        assert(true)
    }
}

# Non-string element -> error
try {
    signal.enableSignals([42])
    assert(false)
} catch e {
    assert(true)
}

# Non-list argument -> error
try {
    signal.enableSignals("SIGUSR1")
    assert(false)
} catch e {
    assert(true)
}

# Bare name without the SIG prefix is accepted and canonicalized
signal.enableSignals([bare])
assert(signal.waitSignal(canon, 0) == false)

print("test_signal_enable_disable: PASS")
