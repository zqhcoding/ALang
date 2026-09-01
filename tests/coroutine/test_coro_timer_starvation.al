# Regression: coroutine starvation while blocked in RunEventLoop (timer path)
#
# Bug: with EVERY coroutine CORO_WAITING (e.g. one waiting on a slow LLM
# first byte, the spinner sleeping 80ms), the VM enters the blocking
# lang::RunEventLoop pump. A firing timer callback ran CoroUnblock (making
# the sleeper READY) but did NOT stop the event loop - unlike posted I/O
# completions, which wrap their callback in StopEventLoop. The loop kept
# waiting on kevent/epoll forever, the READY coroutine never received a
# scheduler slice, its next sleep was never armed, and no timers remained.
# Result: all timer-driven coroutines froze until an external event
# (HTTP chunk / keystroke) stopped the loop.
#
# Fix under test: RunEventLoop exits right after executing a timer
# callback on all platforms (epoll / kqueue / windows), returning control to
# the round-robin scheduler - mirroring PostCompletion semantics.
#
# Portable by design: pure A-Lang using co / time.sleep / a shared dict,
# so run.sh and run.ps1 execute the same coverage on every platform.

import time

shared = {"ticks": 0}
fails = 0

function Check(name, cond) {
    if cond {
        <: "PASS: " + name
    } else {
        extern fails
        fails = fails + 1
        <: "FAIL: " + name
    }
}

# Steady 80ms heartbeat, like the UI spinner in a TUI app.
function Ticker(budget) {
    i = 0
    while i < budget {
        shared["ticks"] = shared["ticks"] + 1
        time.sleep(0.08)
        i = i + 1
    }
}

function Sleepy(ms) {
    time.sleep(ms / 1000.0)
    return ms
}

# Outer awaits an inner coroutine - mirrors an agent turn joining tool
# coroutines while an unrelated UI coroutine keeps animating.
function Outer(ms) {
    inner = co Sleepy(ms)
    return inner.result
}

# ---- Scenario 1: main joins a sleeper while the ticker must stay alive ----

before = shared["ticks"]
t = co Ticker(60)
s = co Sleepy(1500)
r = s.result
after = shared["ticks"]
delta1 = after - before
<: "scenario1 ticks=" + str(delta1) + " sleepMs=" + str(r)
Check("ticker alive during plain join (>=10 ticks / 1500ms)", delta1 >= 10)

# ---- Scenario 2: nested join (hf waits child waits sleep) ----

before = shared["ticks"]
o = co Outer(1200)
r2 = o.result
delta2 = shared["ticks"] - before
<: "scenario2 ticks=" + str(delta2) + " nestedMs=" + str(r2)
Check("ticker alive during nested join (>=8 ticks / 1200ms)", delta2 >= 8)

if fails > 0 {
    <: "FAILED"
    exit(1)
}
<: "ALL PASS"
