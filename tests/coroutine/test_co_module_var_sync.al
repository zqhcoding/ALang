#!al
# Test: coroutine <-> module-variable sync semantics.
#
# Module-level variables must sync bidirectionally at every RunCoroSlice
# slice boundary (resume: main -> coroutine; slice end: coroutine ->
# main), in BOTH scheduling regimes:
#   1. main blocked on .result/.done (RunCoroUntilDone pump);
#   2. main parked on a blocking call (module-level time.sleep / yield):
#      the event loop pumps coroutines while main's live frames sit in
#      mainCoro->stack — the sync must target that frame, not the shell
#      stack left in frameStack_.
# Without the parked-regime sync, every coroutine runs on its
# creation-time snapshot: extern writes are invisible to main AND to
# sibling coroutines (spec 13.5 violation). Assignment WITHOUT extern
# creates a function-local variable in both regimes, like any function.
# Complements SPEC 13.5 (sequential, .result-driven only).

import time

# --- (a) .result-driven: extern write propagates; later coroutines start
#         from the value the previous one published
counter = 0
function Bump(n) {
    extern counter
    i = 0
    while i < n {
        counter = counter + 1
        i = i + 1
    }
}
c1 = co Bump(10)
c1.result
assert(counter == 10)
c2 = co Bump(5)
c2.result
assert(counter == 15)

# --- (b) assignment without extern stays function-local
localProbe = 0
function ShadowLocal() {
    localProbe = 99
    return localProbe
}
c3 = co ShadowLocal()
assert(c3.result == 99)
assert(localProbe == 0)

# --- (c) .result-driven, resume direction: the coroutine sees a main write
#         made after coroutine creation but before its first slice
seen = 1
function ReadAfterResume() {
    extern seen
    yield
    return seen
}
seen = 1
c4 = co ReadAfterResume()
seen = 42
assert(c4.result == 42)

# --- (d) .result-driven, two concurrent coroutines with disjoint extern
#         vars: both survive round-robin interleaving
aTotal = 0
bTotal = 0
function AddA(n) {
    extern aTotal
    i = 0
    while i < n {
        aTotal = aTotal + 1
        i = i + 1
    }
}
function AddB(n) {
    extern bTotal
    i = 0
    while i < n {
        bTotal = bTotal + 1
        i = i + 1
    }
}
ca = co AddA(100)
cb = co AddB(100)
ca.result
cb.result
assert(aTotal == 100)
assert(bTotal == 100)

# --- (e) parked regime: main observes coroutine extern writes made while
#         it was parked (Writer completes during main's sleep)
parkN = 0
function ParkWriter() {
    extern parkN
    i = 0
    while i < 50 {
        parkN = parkN + 1
        i = i + 1
    }
}
cw = co ParkWriter()
time.sleep(0.2)
assert(cw.state == "done")
assert(parkN == 50)
cw.result
assert(parkN == 50)

# --- (f) parked regime: sibling coroutines see each other's extern
#         writes — Reader observes Writer's doneFlag and records it
parkFlag = false
sawFlag = 1
function ParkFlagWriter() {
    extern parkFlag
    i = 0
    while i < 20 {
        i = i + 1
    }
    parkFlag = true
}
function ParkReader() {
    extern parkFlag
    extern sawFlag
    spins = 0
    while sawFlag == 1 && spins < 20000 {
        if parkFlag {
            sawFlag = 0
        }
        time.sleep(0.001)
        spins = spins + 1
    }
}
cf = co ParkFlagWriter()
cr = co ParkReader()
time.sleep(0.2)
assert(sawFlag == 0)
cf.result
cr.result
assert(sawFlag == 0)

<: "coro module var sync OK\n"
