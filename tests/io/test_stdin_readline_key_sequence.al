#!al
# Guard (Windows console): a navigation key reaches the process as a
# synthesized terminal sequence (Up arrives as ESC [ A, Delete as ESC [ 3 ~).
# readRaw() delivers those bytes to key-reading programs; a line reader must
# not count them as line text. Before the fix readLine() returned the sequence
# as a line of its own, which drove the REPL into continuation mode on the
# first Up keypress. POSIX terminals hand line input to the tty line
# discipline, which owns the arrow keys, so the scenario exists on the Windows
# console path only.
import fs
import os
import path
import pty
import sys
import time

if sys.platform != "windows" {
    print("SKIP: Windows console navigation keys only")
    exit(0)
}

alBinary = os.getEnv("AL_TEST_BIN")
assert(alBinary != void && alBinary.len > 0, "AL_TEST_BIN env not set (run.sh must export AL_TEST_BIN)")

childPath = path.join(path.dirName(sys.argv[0]), ".tmp_stdin_keyseq_child_" + str(os.pid()) + ".al")
# One line read, then a three-byte key read; both reported in hex.
childScript = "#!al\n"
childScript = childScript + "l = readLine()\n"
childScript = childScript + "print(\"L=\" + l.bytes().hex())\n"
childScript = childScript + "k = readRaw(3)\n"
childScript = childScript + "print(\"K=\" + k.bytes().hex())\n"
fs.writeFile(childPath, childScript)

function ReadUntil(handle, marker, ms) {
    buf = ""
    deadline = time.timeMs() + ms
    while time.timeMs() < deadline {
        buf = buf + handle.read(400)
        if buf.contains(marker) {
            return buf
        }
        time.sleep(0.02)
    }
    return buf
}

try {
    p = pty.spawn([alBinary, childPath], 30, 80, {})
    try {
        # Navigation keys between the keystrokes of one line: Up and Delete
        # contribute no text, so the line reads back as "hello".
        p.write("he")
        time.sleep(0.2)
        p.write("\x1b[A")
        time.sleep(0.2)
        p.write("\x1b[3~")
        time.sleep(0.2)
        p.write("llo\r")
        out = ReadUntil(p, "L=", 5000)
        assert(out.contains("L=68656c6c6f"), "navigation keys must not become line text, got: " + out)

        # A byte reader still receives the sequence: Down is ESC [ B.
        p.write("\x1b[B")
        out = ReadUntil(p, "K=", 5000)
        assert(out.contains("K=1b5b42"), "readRaw must deliver the navigation key sequence, got: " + out)
    } finally {
        p.close()
    }
} finally {
    if fs.exists(childPath) {
        fs.removeFile(childPath)
    }
}
<: "test_stdin_readline_key_sequence: PASS\n"
