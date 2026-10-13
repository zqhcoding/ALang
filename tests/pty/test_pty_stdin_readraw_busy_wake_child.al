#!al
# Child half of the parked-readRaw busy-main reproduction. Mirrors the
# frozen TUI shape: raw-mode stdin, a reader coroutine parked on
# readRaw(1), and a main coroutine that stays busy - simulated frame work
# plus a bounded 1ms channelSelect park every pass, exactly like the app's
# frame loop. Each single-character token the parent writes must wake the
# parked reader; the child prints <token>GOT per round and exits 0 after
# three rounds. A self-timeout exits 3 with the round state so the parent
# transcript shows which round stalled.

import sys
import time

# Standalone runner guard: this script is a helper spawned by
# test_pty_stdin_readraw_busy_wake.al with the "run" argument. Run directly
# (no argument) it would park on real stdin, so it self-skips instead.
if sys.argv.len < 2 {
    <: "SKIP: helper child, run via test_pty_stdin_readraw_busy_wake.al\n"
    exit(0)
}

setRawMode(true)

state = {"got": 0}
dead = time.monotonicMs() + 12000

reader = co {
    try {
        while true {
            b = readRaw(1)
            if b == void {
                break
            }
            if b.len == 1 && b != "\n" {
                state["got"] = state["got"] + 1
                <: b + "GOT\n"
                if state["got"] >= 3 {
                    break
                }
            }
        }
    } catch e {
        <: "READER-ERR: " + str(e) + "\n"
    }
}

<: "READY\n"

# Busy main loop: mirrors the frozen app - real per-pass work plus a
# bounded 1ms wait, never a full idle park.
tickCh = channel(1)
spin = 0
lastBeat = time.monotonicMs()
while state["got"] < 3 && time.monotonicMs() < dead {
    x = 0
    i = 0
    while i < 30000 {
        x += i
        i += 1
    }
    spin += 1
    channelSelect([[tickCh, "recv"]], 1)
    if time.monotonicMs() - lastBeat >= 1000 {
        lastBeat = time.monotonicMs()
        <: %"HB{state["got"]}\n"
    }
}

if state["got"] >= 3 {
    <: %"ALLDONE spins={spin}\n"
    exit(0)
}
<: %"HANG got={state["got"]} spins={spin}\n"
exit(3)
