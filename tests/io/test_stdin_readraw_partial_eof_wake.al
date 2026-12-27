#!al
# Guard: EOF on pipe stdin wakes a reader that is already parked. The child
# asks for more bytes than arrive, consumes the chunk, and parks again; only
# then does the parent close its write side. readRaw must return the partial
# buffer promptly and the next readLine must see EOF. Before the fix the
# Windows pipe reader pushed the EOF sentinel without waking the parked
# reader, so the child never ran again and the parent's wait() blocked
# forever.
import fs
import os
import path
import sys
import time

alBinary = os.getEnv("AL_TEST_BIN")
assert(alBinary != void && alBinary.len > 0, "AL_TEST_BIN env not set (run.sh must export AL_TEST_BIN)")

childPath = path.join(path.dirName(sys.argv[0]), ".tmp_stdin_partial_eof_child_" + str(os.pid()) + ".al")
# The watchdog turns a regression (a read parked forever) into a bounded
# non-zero exit instead of an immortal child process.
childScript = "#!al\n"
childScript = childScript + "import time\n"
childScript = childScript + "function Watchdog() {\n"
childScript = childScript + "    time.sleep(8.0)\n"
childScript = childScript + "    print(\"WATCHDOG\")\n"
childScript = childScript + "    exit(9)\n"
childScript = childScript + "}\n"
childScript = childScript + "co Watchdog()\n"
childScript = childScript + "b = readRaw(16)\n"
childScript = childScript + "print(\"RAW=\" + str(b.len))\n"
childScript = childScript + "l = readLine()\n"
childScript = childScript + "print(\"LINE_VOID=\" + str(l == void))\n"
fs.writeFile(childPath, childScript)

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
    p.write("hello")
    # The child consumes the five bytes, finds them short of sixteen, and
    # parks again before the write side closes.
    time.sleep(1.0)
    start = time.timeMs()
    p.closeStdin()
    out = ReadUntil(p, "LINE_VOID=", 8000)
    elapsed = time.timeMs() - start
    assert(out.contains("RAW=5") && out.contains("LINE_VOID=true"),
           "EOF must wake the parked reader and return the partial buffer, got: " + out)
    assert(elapsed < 6000, "EOF must be delivered without waiting for the watchdog, took ms: " + str(elapsed))
    assert(not out.contains("WATCHDOG"), "the child reached its watchdog, got: " + out)
    rc = p.wait()
    assert(rc == 0, "the child must exit cleanly, got: " + str(rc))
} finally {
    if fs.exists(childPath) {
        fs.removeFile(childPath)
    }
}
<: "test_stdin_readraw_partial_eof_wake: PASS\n"
