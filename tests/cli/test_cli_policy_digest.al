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
out = os.popen("\"" + bin + "\" --permission --allow-fs-read=" + grantPath + " --event-fd=1 \"" + script +
               "\" 2>/dev/null")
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
               " --event-fd=1 \"" + script + "\" >/dev/null 2>&1")
assert(ok == 0, "matching expected policy digest must succeed: " + str(ok))
mismatch = os.system("\"" + bin + "\" --permission --allow-fs-read=" + grantPath +
                     " --expect-policy-digest=deadbeef \"" + script + "\" >/dev/null 2>&1")
assert(mismatch != 0, "policy digest mismatch must fail closed")
broker = os.system("\"" + bin + "\" --permission --permission-broker=\"" + scratch +
                   "/no-such-broker.sock\" \"" + script + "\" >/dev/null 2>&1")
assert(broker != 0, "missing permission broker must fail closed")
print("PASS cli policy digest")
