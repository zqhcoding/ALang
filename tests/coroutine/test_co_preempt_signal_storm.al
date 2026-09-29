#!al
# M:N + signal async preemption scenarios (SIGURG). The preemption pipeline:
# SIGURG -> per-thread TLS flag -> interpreter slice-cadence check (64
# instructions) or compiled-trace back-edge tick -> slice yield. These
# scenarios hammer every response point with signal bursts and assert exact
# results: a preemption must end a slice, never the work.
#
# Platform note: SIGURG is 16 on macOS, 23 on Linux (os.uname() decides).
# Windows has no POSIX signal delivery (os.kill unsupported); the preemption
# pipeline there is timer-slice based and covered by the other co tests.
import os
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (SIGURG preemption storm)"
    exit(0)
}

u = os.uname()
sigurg = 23                     # Linux
if u["sysname"] == "Darwin" {
    sigurg = 16                 # macOS
}
pid = os.pid()

# Scenario 1: worker hot loops under signal bursts. The loop shape gets JIT
# traced (hot back-edges -> the trace back-edge response point) and the
# counter spans many slices (the interpreter cadence response point).
counters = {"a": 0, "b": 0}
done = atomic(0)

function BurnA(n) {
    extern counters, done
    c = 0
    i = 0
    while i < n {
        c = c + 1
        i = i + 1
    }
    counters["a"] = counters["a"] + c
    done.add(1)
}

function BurnB(n) {
    extern counters, done
    c = 0
    i = 0
    while i < n {
        c = c + 2
        i = i + 1
    }
    counters["b"] = counters["b"] + c
    done.add(1)
}

wa = co BurnA(200000)
wb = co BurnB(200000)
fires = 0
while done.get() < 2 && fires < 400 {
    os.kill(pid, sigurg)
    fires = fires + 1
    time.sleep(0.002)
}
wa.wait(30000)
wb.wait(30000)
assert(counters["a"] == 200000, "burn a: " + str(counters["a"]))
assert(counters["b"] == 400000, "burn b: " + str(counters["b"]))

# Scenario 2: the MAIN coro's own hot loop under bursts. A worker fires
# between the main coro's slices (the pump round-robin); the main loop's
# result must be exact and its trace must yield-and-resume transparently.
mcount = {"v": 0, "fired": 0}
function FireWorker(n) {
    extern mcount
    extern sigurg
    extern pid
    i = 0
    while i < n {
        os.kill(pid, sigurg)
        i = i + 1
    }
    mcount["fired"] = n
}
wf = co FireWorker(300)
mc = 0
i = 0
while i < 300000 {
    mc = mc + 1
    i = i + 1
}
mcount["v"] = mc
wf.wait(30000)
assert(mcount["v"] == 300000, "main burn: " + str(mcount["v"]))
assert(mcount["fired"] == 300, "fires: " + str(mcount["fired"]))

# Scenario 3: native calls (time.sleep) under bursts. Preemption is
# deferred to the call's completion - no bogus results, no lost sleeps.
slept = atomic(0)
function Sleeper(n) {
    extern slept
    i = 0
    while i < n {
        time.sleep(0.001)
        i = i + 1
    }
    slept.add(n)
}
s1 = co Sleeper(50)
s2 = co Sleeper(50)
fi = 0
while slept.get() < 100 && fi < 400 {
    os.kill(pid, sigurg)
    fi = fi + 1
    time.sleep(0.001)
}
s1.wait(30000)
s2.wait(30000)
assert(slept.get() == 100, "sleeps: " + str(slept.get()))

# Scenario 4: coros parked on a channel recv during bursts. The flag waits
# harmlessly while parked; after the wake the coro consumes it at its next
# cadence check and continues normally.
results = []
ch = channel()
function ParkRecv() {
    extern results
    extern ch
    v = ch.recv()
    results.append(v)
}
p1 = co ParkRecv()
p2 = co ParkRecv()
time.sleep(0.05)
fi = 0
while fi < 20 {
    os.kill(pid, sigurg)
    fi = fi + 1
    time.sleep(0.002)
}
ch.send("x1")
ch.send("x2")
p1.wait(30000)
p2.wait(30000)
assert(results.len == 2, "parked results: " + str(results.len))
seen1 = false
seen2 = false
for v : results {
    if v == "x1" {
        seen1 = true
    }
    if v == "x2" {
        seen2 = true
    }
}
assert(seen1 && seen2, "parked values: " + results.toString())
<: "PASS: M:N signal preemption scenarios"
