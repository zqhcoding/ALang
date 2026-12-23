#!al
# The startup policy_effective event carries the normalized policy with an
# always-explicit sandbox object and a stable digest; --expect-policy-digest
# verifies the digest and fails closed on mismatch.
import os
import sys
import fs
import json
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
scratch = os.mkTmpDir()
script = scratch + "/ok.al"
fs.writeFile(script, "print(\"ok\")\n")

grantPath = sys.platform == "windows" ? scratch : "/tmp"
stderrDiscard = sys.platform == "windows" ? " 2>NUL" : " 2>/dev/null"
outputDiscard = sys.platform == "windows" ? " >NUL 2>&1" : " >/dev/null 2>&1"

r = os.popen(%"{bin} --permission --allow-fs-read={grantPath} --event-fd=1 {script}{stderrDiscard}")
digest = ""
found = false
for line : r.split("\n") {
  if line.find("\"policy_effective\"") >= 0 {
    ev = json.parse(line)
    assert(ev.schemaVersion == 1, "event schemaVersion must be 1")
    assert(ev.sessionId != void && ev.sessionId != "", "sessionId missing")
    assert(ev.errorCode != void && ev.errorCode != "", "errorCode missing")
    assert(ev.details.digest != void && ev.details.digest != "", "policy digest missing")
    assert(ev.details.sandbox != void, "sandbox state must be an explicit object")
    assert(ev.details.sandbox.status == "disabled", "no sandbox configured must report disabled")
    assert(ev.details.sandbox.backend == "none", "no sandbox configured must report backend none")
    digest = ev.details.digest
    found = true
  }
}
assert(found, "policy_effective event missing")

ok = os.system(%"{bin} --permission --allow-fs-read={grantPath} --expect-policy-digest={digest} {script}{outputDiscard}")
assert(ok == 0, "matching expected digest must start")
bad = os.system(%"{bin} --permission --allow-fs-read={grantPath} --expect-policy-digest=deadbeef {script}{outputDiscard}")
assert(bad != 0, "digest mismatch must fail closed")

# policy-locked ignores environment-added grants: the locked child gets no
# fs-write grant even though AL_OPTIONS carries one for the scratch root.
fs.writeFile(script, "import fs\ntry {\n  fs.writeFile(\"" + scratch +
                          "/locked.txt\", \"x\")\n  exit(0)\n} catch e : CapabilityError {\n  exit(9)\n}\n")
envWide = os.system("AL_OPTIONS=--allow-fs-write=" + scratch + " " + %"{bin} --permission --policy-locked {script} >/dev/null 2>&1")
assert(envWide != 0, "policy-locked must refuse environment-added grants")

fs.removeTree(scratch)
<: "PASS: verification effective policy"
