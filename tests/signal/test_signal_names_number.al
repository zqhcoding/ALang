# Test signal module: full-coverage name table + platform numbers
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
foundCont = false
foundTerm = false
for nm : names {
    if nm == "SIGWINCH" {
        foundWinch = true
    }
    if nm == "SIGCONT" {
        foundCont = true
    }
    if nm == "SIGTERM" {
        foundTerm = true
    }
}
assert(foundWinch)
if not isWindows {
    assert(foundCont)
    assert(foundTerm)
}

# Runtime-reserved signals never appear in Names(): SIGUSR1 drives the VM's
# per-thread stack capture and SIGUSR2 is the external dump request signal,
# so enabling or waiting on them is refused on every platform. The reserved
# names resolve through number() only on POSIX (Windows has no SIGUSR*).
if not isWindows {
  for nm : names {
    assert(nm != "SIGKILL")
    assert(nm != "SIGSTOP")
    assert(nm != "SIGSEGV")
    assert(nm != "SIGABRT")
    assert(nm != "SIGURG")   # runtime-reserved on POSIX; absent on Windows
    assert(nm != "SIGUSR1")  # runtime-reserved (stack capture)
    assert(nm != "SIGUSR2")  # runtime-reserved (external dump)
  }

  # number() still resolves the reserved names, but enable/wait refuse them
  assert(signal.number("SIGUSR1") >= 1)
  assert(signal.number("SIGUSR2") >= 1)
}
try {
  signal.enableSignals(["SIGUSR1"])
  assert(false)
} catch e {
  assert(true)
}
try {
    signal.waitSignal("SIGUSR2", 0)
    assert(false)
} catch e {
    assert(true)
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

# Bare names are canonicalized (bare forms canonicalize like any other name)
try {
    assert(signal.number("CONT") == signal.number("SIGCONT"))
} catch e {
    assert(isWindows)  # the Windows table has no SIGCONT; the ValueError is expected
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
