#!al
# Guard: the al verify control channel over stdio works on every platform
# (Windows included, through the standard handles): the host writes JSON
# command lines to the child's stdin and reads one reply line per command
# from its stdout. Covers hello, advanceTime driving the virtual sleep, and
# shutdown on a run whose script ends without virtual waiting.
import fs
import os
import path
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
child = dir + "/verify_child_clock.al"
outPath = scratch + "/r.txt"
readyPath = outPath + ".ready"

function ReadReply(p) {
    buf = ""
    for i : range(100) {
        chunk = p.read()
        buf = buf + chunk
        if buf.find("\n") >= 0 {
            break
        }
        time.sleep(0.05)
    }
    return buf
}

srv = os.spawn([bin, "verify", "--verify-seed=7", "--verify-epoch-ms=1700000000000", "--control=stdio", child,
                outPath])

srv.write("{\"id\":1,\"cmd\":\"hello\"}\n")
hello = ReadReply(srv)
assert(hello.find("\"ok\":true") >= 0, "hello round trip failed: " + hello)
assert(hello.find("\"deterministic\"") >= 0, "hello must carry the effective policy state: " + hello)

ready = false
for i : range(200) {
    if fs.exists(readyPath) {
        ready = true
        break
    }
    time.sleep(0.05)
}
assert(ready, "the verify child never started sleeping")
# The child registers sleep(10) right after the marker; the settle delay
# keeps the advance safely behind the registration.
time.sleep(0.2)

srv.write("{\"id\":2,\"cmd\":\"advanceTime\",\"ms\":10000}\n")
reply = ReadReply(srv)
assert(reply.find("\"ok\":true") >= 0, "advanceTime round trip failed: " + reply)
# The advance completes the child's virtual sleep, so its run (and the
# control server) ends by itself.
srv.closeStdin()
srv.wait()
assert(srv.exitCode() == 0, "the verify run must exit cleanly, got: " + str(srv.exitCode()))

r = fs.readFile(outPath)
parts = r.split(":")
assert(parts[0] == "0", "virtual monotonic clock must start at 0, got " + parts[0])
assert(parts[1] == "10000", "advanceTime(10000) must wake sleep(10), got " + parts[1])
assert(parts[2] == "1700000010000", "virtual wall clock must follow advance, got " + parts[2])

# shutdown: the child blocks on a REAL command (os.system runs outside the
# virtual clock), so the host's shutdown reaches the server before the script
# ends, and the run exits cleanly afterwards.
quickChild = scratch + "/quick.al"
realSleep = sys.platform == "windows" ? "ping -n 6 127.0.0.1 >NUL" : "sleep 5"
fs.writeFile(quickChild, "import os\nos.system(\"" + realSleep + "\")\n")
quick = os.spawn([bin, "verify", "--control=stdio", quickChild])
quick.write("{\"id\":1,\"cmd\":\"hello\"}\n")
quickHello = ReadReply(quick)
assert(quickHello.find("\"ok\":true") >= 0, "quick hello round trip failed: " + quickHello)
quick.write("{\"id\":2,\"cmd\":\"shutdown\"}\n")
quickBye = ReadReply(quick)
assert(quickBye.find("\"ok\":true") >= 0, "shutdown round trip failed: " + quickBye)
quick.closeStdin()
quick.wait()
assert(quick.exitCode() == 0, "the shutdown run must exit cleanly, got: " + str(quick.exitCode()))

fs.removeTree(scratch)
print("PASS cli verify control stdio")
