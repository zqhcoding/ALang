# Test signal module: enableSignals / disableSignals + error cases (SPEC 12.3.13)
import signal

# enableSignals accepts a list; enabling is a union of all listed signals
signal.enableSignals(["SIGUSR1"])
signal.enableSignals(["SIGUSR2", "SIGWINCH"])

# A freshly enabled signal has nothing pending: non-blocking probe -> false
assert(signal.waitSignal("SIGUSR1", 0) == false)
assert(signal.waitSignal("SIGUSR2", 0) == false)
assert(signal.waitSignal("SIGWINCH", 0) == false)

# Wait on a never-enabled signal -> ValueError
try {
    signal.waitSignal("SIGTERM", 0)
    assert(false)
} catch e {
    assert(true)
}

# After disableSignals, Wait errors again (not enabled)
signal.disableSignals(["SIGUSR1"])
try {
    signal.waitSignal("SIGUSR1", 0)
    assert(false)
} catch e {
    assert(true)
}

# Re-enable works after disable
signal.enableSignals(["SIGUSR1"])
assert(signal.waitSignal("SIGUSR1", 0) == false)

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
signal.enableSignals(["HUP"])
assert(signal.waitSignal("SIGHUP", 0) == false)

print("test_signal_enable_disable: PASS")
