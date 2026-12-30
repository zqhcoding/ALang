#!al
# Guard: effective policy exposes a stable digest and sandbox state; the host
# can require an expected digest, and a missing policy broker fails closed.
import os
import sys
import path
import fs
import json

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
script = scratch + "/ok.al"
fs.writeFile(script, "print(\"ok\")\n")
# The grant only has to exist as a prefix; POSIX uses /tmp, Windows grants the
# scratch directory itself.
grantPath = sys.platform == "windows" ? scratch : "/tmp"
stderrDiscard = sys.platform == "windows" ? " 2>NUL" : " 2>/dev/null"
outputDiscard = sys.platform == "windows" ? " >NUL 2>&1" : " >/dev/null 2>&1"
out = os.popen("\"" + bin + "\" --permission --allow-fs-read=" + grantPath + " --event-fd=1 \"" + script + "\"" +
               stderrDiscard)
digest = ""
for line : out.split("\n") {
    if line.find("\"policy_effective\"") >= 0 {
        ev = json.parse(line)
        assert(ev.sessionId != void && ev.sessionId != "", "missing sessionId: " + line)
        assert(ev.errorCode != void && ev.errorCode != "", "missing errorCode: " + line)
        assert(ev.details.digest != void && ev.details.digest != "", "missing policy digest: " + line)
        assert(ev.details.sandbox != void, "missing sandbox state: " + line)
        digest = ev.details.digest
    }
}
assert(digest != "", "policy_effective event missing: " + out)
ok = os.system("\"" + bin + "\" --permission --allow-fs-read=" + grantPath + " --expect-policy-digest=" + digest +
               " --event-fd=1 \"" + script + "\"" + outputDiscard)
assert(ok == 0, "matching expected policy digest must succeed: " + str(ok))
mismatch = os.system("\"" + bin + "\" --permission --allow-fs-read=" + grantPath +
                     " --expect-policy-digest=deadbeef \"" + script + "\"" + outputDiscard)
assert(mismatch != 0, "policy digest mismatch must fail closed")
# A failed broker handshake exits non-zero and records a broker_lost event
# whose status names the handshake failure.
evFile = scratch + "/broker_events.txt"
errDiscard = sys.platform == "windows" ? "2>NUL" : "2>/dev/null"
broker = os.system("\"" + bin + "\" --permission --permission-broker=\"" + scratch +
                   "/no-such-broker.sock\" --event-fd=1 \"" + script + "\" >\"" + evFile + "\" " + errDiscard)
assert(broker != 0, "missing permission broker must fail closed")
lost = ""
for line : fs.readFile(evFile).split("\n") {
    if line.find("\"broker_lost\"") >= 0 {
        lost = line
    }
}
assert(lost != "", "broker_lost event missing: " + fs.readFile(evFile))
lostEv = json.parse(lost)
assert(lostEv.details.status == "broker_failed", "broker_lost must carry the handshake status: " + lost)
print("PASS cli policy digest")
