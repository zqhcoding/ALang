#!al
# Guard: readLine() splits input on line terminators only, never on the
# writer's write boundaries. stdin reaches the reader as stream chunks (pipe
# reads, pseudo-terminal writes, console keystrokes); a chunk without a line
# terminator starts a line, and the reader waits for the rest of that line
# instead of returning the fragment as a line of its own. A fragment that is
# still unterminated when stdin reaches EOF is the final line. feedInput() is
# not covered here: one feed is one complete input record by contract.
import fs
import os
import path
import sys
import time

alBinary = os.getEnv("AL_TEST_BIN")
assert(alBinary != void && alBinary.len > 0, "AL_TEST_BIN env not set (run.sh must export AL_TEST_BIN)")

childPath = path.join(path.dirName(sys.argv[0]), ".tmp_stdin_split_child_" + str(os.pid()) + ".al")
# The child reports every line it reads as its index, byte length and hex.
childScript = "#!al\n"
childScript = childScript + "i = 0\n"
childScript = childScript + "while i < 6 {\n"
childScript = childScript + "    l = readLine()\n"
childScript = childScript + "    if l == void {\n"
childScript = childScript + "        print(\"EOF\")\n"
childScript = childScript + "        break\n"
childScript = childScript + "    }\n"
childScript = childScript + "    print(\"L\" + str(i) + \"=\" + str(l.len) + \":\" + l.bytes().hex())\n"
childScript = childScript + "    i += 1\n"
childScript = childScript + "}\n"
fs.writeFile(childPath, childScript)

# A pipe carries no line discipline, so every write arrives as a chunk of its
# own. read() is non-blocking; poll until the marker shows up.
function ReadUntil(handle, marker, ms) {
    buf = ""
    deadline = time.timeMs() + ms
    while time.timeMs() < deadline {
        buf = buf + handle.read()
        if buf.contains(marker) {
            return buf
        }
        time.sleep(0.02)
    }
    return buf
}

try {
    p = os.spawn([alBinary, childPath])

    # One line delivered as two writes: the reader must not return "hel".
    p.write("hel")
    time.sleep(0.3)
    p.write("lo\n")
    out = ReadUntil(p, "L0=", 5000)
    assert(out.contains("L0=5:68656c6c6f"), "a line split across two writes must read back whole, got: " + out)

    # Per-keystroke delivery: three single-character writes, then Enter.
    p.write("a")
    time.sleep(0.15)
    p.write("b")
    time.sleep(0.15)
    p.write("c")
    time.sleep(0.15)
    p.write("\n")
    out = ReadUntil(p, "L1=", 5000)
    assert(out.contains("L1=3:616263"), "single-character writes must join into one line, got: " + out)

    # Two lines in one write: the terminator, not the chunk, ends a line.
    p.write("x\ny\n")
    out = ReadUntil(p, "L3=", 5000)
    assert(out.contains("L2=1:78") && out.contains("L3=1:79"),
           "one write carrying two lines must read as two lines, got: " + out)

    # An unterminated fragment at EOF is the final line, not a lost byte.
    p.write("tail")
    time.sleep(0.3)
    p.closeStdin()
    out = ReadUntil(p, "EOF", 5000)
    assert(out.contains("L4=4:7461696c"), "the unterminated fragment before EOF must be the final line, got: " + out)
    assert(out.contains("EOF"), "readLine must return void after the final fragment, got: " + out)
    rc = p.wait()
    assert(rc == 0, "the child must exit cleanly, got: " + str(rc))
} finally {
    if fs.exists(childPath) {
        fs.removeFile(childPath)
    }
}
<: "test_stdin_readline_split_writes: PASS\n"
