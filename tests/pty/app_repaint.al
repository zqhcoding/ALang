#!al
# Repaint fixture app: a resident raw-mode TUI that keeps repainting a
# full-screen frame from a background coroutine while the main loop answers
# every keypress with a "KEY:<seq>:<ord>" line. This mirrors the interaction
# shape where the downstream e2e saw keys disappear: the application is
# redrawing continuously (navigation / window operations) while input
# arrives. Quit on "q" / Ctrl-C with exit 0; a deadline guard exits 3 if the
# driver ever stops responding, so a leaked fixture cannot hang the host.
#
# Companion of tests/pty/test_pty_conpty_repaint_key_delivery.al and the
# zero-ALang control under tests/pty/conpty_drop/ (issue_134).
import os
import time

setRawMode(true)
<: "repaint-app ready\n"

seq = 0
frame = 0
running = true

# AL_PROBE_ONEWRITE=1 merges the frame into a single stdout write before
# emitting (mitigation probe: fewer, larger output ops narrow the ConPTY
# parser interleave windows the injected key can be swallowed in).
oneWrite = false
owv = os.getEnv("AL_PROBE_ONEWRITE")
if owv != void && owv == "1" {
    oneWrite = true
}

function PaintLoop() {
    extern frame
    extern running
    extern oneWrite
    while running {
        frame += 1
        # A full-screen repaint: cursor home, clear the line, rewrite the
        # header, jump down, rewrite a body row - the byte shape of a live
        # TUI frame. ~50 frames/s keeps the ConPTY output path busy across
        # the whole injection window.
        l1 = chr(27) + "[H" + chr(27) + "[KRPLT f=" + str(frame)
            + " aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n"
        l2 = chr(27) + "[8Brplt b=" + str(frame)
            + " bbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\n"
        if oneWrite {
            <: l1 + l2
        } else {
            <: l1
            <: l2
        }
        time.sleep(0.02)
    }
}
co PaintLoop()

start = time.timeMs()
while time.timeMs() - start < 30000 {
    b = readRaw(1)
    if b == void {
        continue
    }
    if b == "q" || b == chr(3) {
        running = false
        setRawMode(false)
        <: "bye\n"
        exit(0)
    }
    seq += 1
    <: "KEY:" + str(seq) + ":" + str(ord(b)) + "\n"
}
running = false
setRawMode(false)
exit(3)
