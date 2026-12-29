#!al
# Sandbox orchestration fails closed: a missing or unparsable policy file
# aborts startup before the script runs, an unexpressible constraint (a
# malformed display value; a path deny list or an executable allowlist on
# the backends that cannot express them) fails with its diagnostic.
import os
import fs
import gov_util
import sys

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
child = dir + "/sandbox_child.al"

missing = os.system(%"{bin} --sandbox-os=/tmp/alang_no_such_policy.json {child} >/dev/null 2>&1")
assert(missing != 0, "missing sandbox policy must fail closed")

scratch = os.mkTmpDir()
badPath = scratch + "/bad.json"
bad = os.system(%"{bin} --sandbox-os={badPath} {child} >/dev/null 2>&1")
assert(bad != 0, "unparsable sandbox policy must fail closed")

# Unexpressible constraints fail closed before any backend probe, so they
# hold on every host: a malformed display value everywhere, a path deny
# list on Linux, an executable allowlist on Linux and Windows.
displayPath = scratch + "/display.json"
fs.writeFile(displayPath,
             "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch +
             "\"]},\"net\":\"none\",\"display\":\"yes\"}")
displayBad = os.system(%"{bin} --sandbox-os={displayPath} {child} >/dev/null 2>&1")
assert(displayBad != 0, "a non-bool display value must fail closed")

function DeniedPathPolicy() {
    return "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch + "\"],\"deny\":[\"/nonexistent-alang-deny\"]},\"net\":\"none\"}"
}

function ExecPolicy() {
    return "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + scratch + "\"]},\"net\":\"none\",\"exec\":[\"/bin/nonexistent-alang-exec\"]}"
}

if sys.platform == "linux" {
    denyPath = scratch + "/deny.json"
    fs.writeFile(denyPath, DeniedPathPolicy())
    denied = os.popen(%"{bin} --sandbox-os={denyPath} {child} 2>&1")
    assert(denied.find("cannot subtract denied paths") >= 0, "a path deny list must fail closed on Linux: {denied}")
}
if sys.platform == "linux" || sys.platform == "windows" {
    execPath = scratch + "/exec.json"
    fs.writeFile(execPath, ExecPolicy())
    listed = os.popen(%"{bin} --sandbox-os={execPath} {child} 2>&1")
    assert(listed.find("cannot express an executable allowlist") >= 0,
           "an executable allowlist must fail closed on this platform: {listed}")
}

fs.removeTree(scratch)
<: "PASS: verification sandbox fail closed"
