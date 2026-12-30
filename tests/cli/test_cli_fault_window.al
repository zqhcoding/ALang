#!al
# Guard: a fault-injection window follows the injected virtual clock - the
# rule stops firing when the host advances the virtual time past the window,
# never because real time elapsed - and the injected errors carry the
# configured errno with the verification source on the event.
import fs
import os
import path
import sys
import time

bin = sys.executable
nullDev = sys.platform == "windows" ? "nul" : "/dev/null"
dir = path.dirName(sys.argv[0])
child = dir + "/fault_window_child.al"
scratch = os.mkTmpDir()
target = scratch + "/target.txt"
out = scratch + "/out.txt"

function ReadReply(p) {
    buf = ""
    for i : range(100) {
        buf = buf + p.read()
        if buf.find("\n") >= 0 {
            break
        }
        time.sleep(0.02)
    }
    return buf
}

# Window: attempts at virtual 0/100/200/300 hit the rule, 400/500 pass.
if fs.exists(out) {
    fs.removeFile(out)
}
proc = os.spawn([bin, "verify", "--verify-seed=7",
                 "--fault-inject=fs.write:" + target + ":13:50:300", "--control=stdio", child, "win", target, out])
ready = false
for i : range(200) {
    if fs.exists(out) {
        ready = true
        break
    }
    time.sleep(0.05)
}
assert(ready, "the fault-window child never logged its first attempt")

function LoggedSteps() {
    text = fs.readFile(out)
    n = 0
    for line : text.split("\n") {
        if line != "" {
            n = n + 1
        }
    }
    return n
}

for k : range(6) {
    if k > 0 {
        proc.write("{\"id\":1,\"cmd\":\"advanceTime\",\"ms\":100}\n")
        reply = ReadReply(proc)
        assert(reply.find("\"ok\":true") >= 0, "advanceTime round trip failed: " + reply)
    }
    seen = false
    for i : range(100) {
        if LoggedSteps() >= k + 1 {
            seen = true
            break
        }
        time.sleep(0.02)
    }
    assert(seen, "the child logged only " + str(LoggedSteps()) + " attempts before step " + str(k + 1))
    # Let the child finish its bookkeeping and park on its next virtual
    # sleep, so the advance below cannot race the registration.
    time.sleep(0.2)
}
# The child parks on one last virtual sleep after its final attempt: advance
# it out before closing the control channel.
proc.write("{\"id\":1,\"cmd\":\"advanceTime\",\"ms\":100}\n")
reply = ReadReply(proc)
assert(reply.find("\"ok\":true") >= 0, "advanceTime round trip failed: " + reply)
proc.closeStdin()
assert(proc.wait() == 0, "the fault-window run failed")
text = fs.readFile(out)
assert(text == "F@0\nF@100\nF@200\nF@300\nS@400\nS@500\n",
       "the injected window did not follow the virtual clock: " + text)

# EACCES: the configured errno arrives as PermissionError and the event
# names the verification source.
r = os.popen("\"" + bin + "\" --fault-inject=fs.write:" + target + ":13:1 --event-fd=1 \"" + child + "\" eac \"" +
             target + "\" \"" + out + "\" 2>" + nullDev + "")
assert(r.find("\"type\":\"fault_injected\"") >= 0, "fault_injected event missing: " + r)
assert(r.find("\"errno\":13") >= 0, "the injected errno is missing on the event: " + r)
assert(r.find("\"source\":\"verification\"") >= 0, "the event must name the verification source: " + r)
assert(fs.readFile(out).find("EAC 13") == 0, "the child did not see PermissionError with errno 13: " + fs.readFile(out))

# A socket connect against an ECONNREFUSED rule fails deterministically at
# the gate, before any real connection attempt.
r2 = os.popen("\"" + bin + "\" --fault-inject=socket.connect:127.0.0.1:111:1 --event-fd=1 \"" + child +
              "\" conn \"" + target + "\" \"" + out + "\" 2>" + nullDev + "")
assert(r2.find("\"errno\":111") >= 0, "the injected connect errno is missing: " + r2)
assert(fs.readFile(out).find("CONN 111") == 0, "the child did not see OSError with errno 111: " + fs.readFile(out))
fs.removeTree(scratch)
print("PASS cli fault window")
