#!al
# Reproduction: a coroutine parked on readRaw(1) over a pty slave must be
# woken when bytes arrive on that tty while the main coroutine stays busy
# (a bounded 1ms channelSelect park per pass, mirroring a TUI frame loop).
#
# Freeze shape under reproduction: the reader parked, the tty input queue
# held readable bytes, the main coroutine kept spinning through render-like
# work with a 1ms bounded wait each pass - and the parked reader was never
# woken (procdump showed "Stdin-Blocked" while FIONREAD reported 1022 bytes
# queued). Expected behavior: every round token the parent writes after the
# child announces READY is read by the parked reader within the round budget.
#
# The child announces READY after entering raw mode and parking its reader;
# the parent then writes one token per round. Three rounds exercise repeated
# park/wake cycles against a busy main. POSIX only (the scenario needs a tty
# slave as the child's stdin).

import os
import pty
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (pty slave as child stdin)\n"
    exit(0)
}

selfPath = sys.argv[0]
parts = selfPath.split("/")
parts.pop(parts.len - 1)
childPath = parts.join("/") + "/test_pty_stdin_readraw_busy_wake_child.al"

p = pty.spawn([sys.executable, childPath, "run"], 24, 80)

transcript = ""

# Read child output until `marker` appears or the budget expires. Returns
# true when the marker was seen.
function WaitFor(marker, budgetMs) {
    end = time.monotonicMs() + budgetMs
    while time.monotonicMs() < end {
        chunk = p.readBytes(20)
        if chunk != void && chunk != "" {
            extern transcript
            transcript = transcript + chunk.decode("utf-8")
            if transcript.contains(marker) {
                return true
            }
        } else {
            time.sleep(0.02)
        }
    }
    return false
}

ok = true

if !WaitFor("READY", 8000) {
    ok = false
    <: "FAIL: child never announced READY\n"
}

rounds = ["1\n", "2\n", "3\n"]
if ok {
    for tok : rounds {
        p.write(tok)
        if !WaitFor(tok[:1] + "GOT", 3000) {
            ok = false
            <: %"FAIL: round {tok} token never woke the parked reader\n"
            break
        }
    }
}

code = -1
if ok {
    code = p.wait()
    if code != 0 {
        ok = false
        <: %"FAIL: child exited with code {code}\n"
    }
} else {
    p.close()
}

if !ok {
    <: "--- transcript ---\n"
    <: transcript + "\n"
    assert(false, "parked readRaw reader was not woken by tty input while the main coroutine was busy")
}

<: "OK: parked readRaw reader woke on tty input across 3 rounds\n"
exit(0)
