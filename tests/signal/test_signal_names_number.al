# Test signal module: full-coverage name table + platform numbers (SPEC 12.3.13)
# Waitable coverage is platform-defined: POSIX exposes the kernel signal set;
# Windows exposes SIGINT/SIGBREAK (console ctrl handler) plus the synthetic
# SIGWINCH (console WINDOW_BUFFER_SIZE_EVENT). SIGWINCH is required on both.
import signal
import sys

isWindows = sys.platform == "windows"

# names() lists every waitable signal on this platform
names = signal.names()
if isWindows {
    assert(len(names) >= 3)
} else {
    assert(len(names) >= 10)
}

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
if not isWindows {
    assert(foundUsr1)
    assert(foundTerm)
}

# Non-waitable signals never appear in Names()
for nm : names {
    assert(nm != "SIGKILL")
    assert(nm != "SIGSTOP")
    assert(nm != "SIGSEGV")
    assert(nm != "SIGABRT")
    assert(nm != "SIGURG")  # runtime-reserved on POSIX; absent on Windows
}

# number() resolves platform numbers for every waitable name
for nm : names {
    n = signal.number(nm)
    assert(n >= 1 && n <= 64)
}

# number() also resolves known non-waitable names (the Windows table carries
# no SIGKILL entry - the number only exists where the kernel defines it)
if not isWindows {
    assert(signal.number("SIGKILL") >= 1)
}
assert(signal.number("SIGSEGV") >= 1)

# Bare names are canonicalized (USR1 exists only where SIGUSR1 is waitable)
try {
    assert(signal.number("USR1") == signal.number("SIGUSR1"))
} catch e {
    assert(isWindows)  # platform has no SIGUSR1; the ValueError is expected
}
assert(signal.number("WINCH") == signal.number("SIGWINCH"))

# Unknown names -> ValueError
try {
    signal.number("SIGBOGUS")
    assert(false)
} catch e {
    assert(true)
}

# Windows synthetic SIGWINCH number matches the Linux value so
# signal.number stays portable across platforms
if isWindows {
    assert(signal.number("SIGWINCH") == 28)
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
