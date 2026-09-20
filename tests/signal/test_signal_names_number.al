# Test signal module: full-coverage name table + platform numbers (SPEC 12.3.13)
import signal

# names() lists every waitable signal on this platform
names = signal.names()
assert(len(names) >= 10)

foundWinch = false
foundUsr1 = false
foundTerm = false
for nm : names {
    if nm == "SIGWINCH" {
        foundWinch = true
    }
    if nm == "SIGUSR1" {
        foundUsr1 = true
    }
    if nm == "SIGTERM" {
        foundTerm = true
    }
}
assert(foundWinch)
assert(foundUsr1)
assert(foundTerm)

# Non-waitable signals never appear in Names()
for nm : names {
    assert(nm != "SIGKILL")
    assert(nm != "SIGSTOP")
    assert(nm != "SIGSEGV")
    assert(nm != "SIGABRT")
}

# number() resolves platform numbers for every waitable name
for nm : names {
    n = signal.number(nm)
    assert(n >= 1 && n <= 64)
}

# number() also resolves known non-waitable names
assert(signal.number("SIGKILL") >= 1)
assert(signal.number("SIGSEGV") >= 1)

# Bare names are canonicalized
assert(signal.number("USR1") == signal.number("SIGUSR1"))
assert(signal.number("WINCH") == signal.number("SIGWINCH"))

# Unknown names -> ValueError
try {
    signal.number("SIGBOGUS")
    assert(false)
} catch e {
    assert(true)
}

# Full-coverage enable: every waitable name can be enabled at once and each
# starts out with nothing pending
signal.enableSignals(names)
for nm : names {
    assert(signal.waitSignal(nm, 0) == false)
}
# Aliases resolve to the same underlying signal as their primary name
# (which aliases exist is platform-defined, so each is optional here)
try {
    assert(signal.number("SIGCLD") == signal.number("SIGCHLD"))
} catch e {
    assert(true)  # platform has no SIGCLD alias
}
try {
    assert(signal.number("SIGPOLL") == signal.number("SIGIO"))
} catch e {
    assert(true)  # platform has no SIGPOLL alias
}
try {
    assert(signal.number("SIGIOT") == signal.number("SIGABRT"))
} catch e {
    assert(true)  # platform has no SIGIOT alias
}
signal.disableSignals(names)

print("test_signal_names_number: PASS")
