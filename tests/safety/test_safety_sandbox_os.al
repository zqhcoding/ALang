#!al
# Guard: OS sandbox policy failures fail closed; on macOS the Seatbelt
# backend enforces writable and denied file paths.
import os
import sys
import path
import fs

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

bin = SysExec()
dir = EntryDir()
child = dir + "/sandbox_child.al"

# macOS /bin/sh is a launcher that execs /bin/bash as the real shell, so
# an executable allowlist has to name the implementation as well.
# Missing policy file must fail before the script runs.
rcBad = os.system("\"" + bin + "\" --sandbox-os=\"/tmp/alang_no_such_sandbox_policy.json\" \"" + child +
                  "\" /tmp/a /tmp/b >/dev/null 2>&1")
assert(rcBad != 0, "missing sandbox policy must fail closed")

if sys.platform == "darwin" {
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch)
    okPath = real + "/ok.txt"
    denyPath = real + "/deny.txt"
    fs.writeFile(denyPath, "secret")
    policyPath = scratch + "/policy.json"
    fs.writeFile(policyPath,
                 "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                 "\"],\"deny\":[\"" + denyPath + "\"]},\"net\":\"none\",\"exec\":[\"/bin/sh\",\"/bin/bash\"]}")
    roProbePath = dir + "/sandbox_ro_probe.txt"
    rc = os.system("\"" + bin + "\" --sandbox-os=\"" + policyPath + "\" \"" + child + "\" \"" + okPath + "\" \"" +
                   denyPath + "\" \"" + roProbePath + "\" >/dev/null 2>&1")
    assert(rc == 0, "macOS sandbox child failed: " + str(rc))
    assert(fs.exists(okPath), "allowed path was not writable under sandbox")
    report = fs.readFile(okPath)
    assert(report.find("RO-DENIED") >= 0, "application dir must be read-only under sandbox: " + report)
    assert(report.find("DENY-WRITE-BLOCKED") >= 0, "denied path was writable under sandbox: " + report)
    assert(report.find("DENY-READ-BLOCKED") >= 0, "denied path was readable under sandbox: " + report)
    assert(fs.exists(okPath + ".child"), "the sandboxed child could not use the allowed path")
    assert(fs.readFile(denyPath) == "secret", "the sandboxed child wrote the denied path")
    assert(!fs.exists(roProbePath), "the application dir was writable under sandbox")

    fs.removeTree(scratch)
    print("PASS safety sandbox os")
} else if sys.platform == "linux" {
    print("SKIP safety sandbox linux backend check on this host")
} else {
    print("SKIP safety sandbox on this platform")
}
