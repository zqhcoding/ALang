#!al
# Guard: the interactive REPL line editor (stdlib/repl/repl_edit/editor.al)
# behaves like a readline-class editor over a pty: raw-mode echo shows the
# composed line, Up recalls history entries (newest first, then older),
# Backspace edits a recalled line in place, Tab completes builtin names,
# Ctrl-C aborts the current line with the ^C marker, Ctrl-D exits, and the
# session history flushes to AL_REPL_HISTORY as lines are accepted. The
# history path is redirected to a scratch file so the user's real
# ~/.al_repl_history is never touched.
import pty
import os
import path
import sys
import time
import fs

# The raw-mode line editor is the interactive path for tty stdin on non-Windows
# platforms; Windows keeps the plain readLine loop (see the REPL section of the
# spec), so the editing contract has nothing to guard there.
if sys.platform == "windows" {
    print("SKIP: the raw-mode line editor is not active on Windows")
    exit(0)
}

function fail(msg) {
    <: "FAIL: " + msg + "\n"
    exit(1)
}

function expect(cond, msg) {
    if not cond {
        fail(msg)
    }
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("AL_TEST_BIN env not set (run.sh must export AL_TEST_BIN)")
}

histPath = path.join(path.dirName(sys.argv[0]), ".tmp_repl_lineedit_history_" + str(os.pid()))
if fs.exists(histPath) {
    fs.removeFile(histPath)
}

function ReadUntil(handle, marker, ms) {
    buf = ""
    deadline = time.timeMs() + ms
    while time.timeMs() < deadline {
        chunk = handle.read(200)
        buf = buf + chunk
        if buf.contains(marker) {
            return buf
        }
        time.sleep(0.02)
    }
    return buf
}

p = pty.spawn([alBinary], 30, 80, {"env": {"AL_REPL_HISTORY": histPath}})
try {
    out = ReadUntil(p, "AL > ", 5000)
    expect(out.contains("ALang REPL"), "the REPL welcome banner must reach the pty: " + out)

    # Assignment (void result, no echo) then an expression over it.
    p.write("x = 7\r")
    p.write("x + 1\r")
    out = ReadUntil(p, "=> 8", 5000)
    expect(out.contains("=> 8"), "the expression over the assigned variable must print => 8: " + out)

    # Up recalls the newest history entry; the raw editor echoes it itself
    # (terminal echo is off, so the redraw carries the composed text).
    p.write("\x1b[A")
    time.sleep(0.3)
    chunk = p.read(400)
    expect(chunk.contains("x + 1"), "Up must recall the newest entry and echo it: " + chunk)

    p.write("\r")
    time.sleep(0.5)
    p.write("\x1b[A\x1b[A")
    time.sleep(0.3)
    chunk = p.read(600)
    expect(chunk.contains("x = 7"), "a second Up must walk to the older entry: " + chunk)

    # In-place edit of the recalled line: Backspace removes the 7, 8 takes
    # its place, and the edited statement evaluates.
    p.write("\x7f8\r")
    time.sleep(0.5)
    p.write("x\r")
    out = ReadUntil(p, "=> 8", 4000)
    expect(out.contains("=> 8"), "the edited recall (x = 8) must evaluate: " + out)

    # Tab completes builtin names: pri<Tab> extends to print.
    p.write("pri\t")
    time.sleep(0.4)
    chunk = p.read(400)
    expect(chunk.contains("print"), "Tab must complete pri to print: " + chunk)
    p.write("\x03")

    # Ctrl-C aborts the current line; the loop continues; Ctrl-D exits.
    time.sleep(0.3)
    chunk = p.read(300)
    expect(chunk.contains("^C"), "Ctrl-C must print the ^C marker and return to the prompt: " + chunk)
    p.write("\x04")
    time.sleep(0.3)
    chunk = p.read(300)
    expect(chunk.contains("Goodbye"), "Ctrl-D on an empty line must exit the REPL: " + chunk)

    # The session flushed every accepted line to the redirected history file.
    expect(fs.exists(histPath), "the history file must exist after the session: " + histPath)
    hist = fs.readFile(histPath)
    expect(hist.contains("x = 7"), "history must carry the first assignment: " + hist)
    expect(hist.contains("x = 8"), "history must carry the edited recall: " + hist)
} finally {
    p.close()
    if fs.exists(histPath) {
        fs.removeFile(histPath)
    }
}

<: "test_repl_lineedit: PASS\n"
