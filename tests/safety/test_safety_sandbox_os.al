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
    # Landlock enforces the read/write subtrees. The read set is narrowed on
    # purpose: a path outside it must be neither readable nor writable, so
    # the secret below lives in a scratch directory the policy never grants.
    # A host whose kernel does not enable the Landlock LSM fail-closes every
    # policy; the enforcement assertions skip with that reason while the
    # unexpressible-constraint assertions below still run.
    bin = SysExec()
    rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin))))
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch)
    writeDir = real + "/write"
    fs.mkDir(writeDir)
    secretDir = os.mkTmpDir()
    secretReal = fs.realpath(secretDir)
    denyPath = secretReal + "/secret.txt"
    fs.writeFile(denyPath, "secret")
    okPath = writeDir + "/ok.txt"
    roProbePath = dir + "/sandbox_ro_probe.txt"
    policyPath = real + "/policy.json"
    fs.writeFile(policyPath,
                 "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal +
                 "\",\"/usr\",\"/etc\",\"/proc\",\"/dev\",\"/sys\"],\"write\":[\"" + writeDir +
                 "\"]},\"net\":\"none\"}")
    probe = os.popen("\"" + bin + "\" --sandbox-os=\"" + policyPath + "\" --code \"print(1)\" 2>&1")
    landlockEnabled = probe.find("Landlock is unavailable") < 0
    if landlockEnabled {
        rc = os.system("\"" + bin + "\" --sandbox-os=\"" + policyPath + "\" \"" + child + "\" \"" + okPath + "\" \"" +
                       denyPath + "\" \"" + roProbePath + "\" >/dev/null 2>&1")
        assert(rc == 0, "Linux sandbox child failed: " + str(rc))
        assert(fs.exists(okPath), "allowed path was not writable under sandbox")
        report = fs.readFile(okPath)
        assert(report.find("RO-DENIED") >= 0, "application dir must be read-only under sandbox: " + report)
        assert(report.find("DENY-WRITE-BLOCKED") >= 0, "path outside the read set was writable under sandbox: " + report)
        assert(report.find("DENY-READ-BLOCKED") >= 0, "path outside the read set was readable under sandbox: " + report)
        assert(fs.exists(okPath + ".child"), "the sandboxed child could not use the allowed path")
        assert(fs.readFile(denyPath) == "secret", "the sandboxed child wrote the path outside the read set")
        assert(!fs.exists(roProbePath), "the application dir was writable under sandbox")
    }

    # Constraints the Landlock backend cannot express must fail closed with
    # the documented diagnostics (rejected before the backend probe, so they
    # hold on every host).
    denyPolicy = real + "/deny.json"
    fs.writeFile(denyPolicy,
                 "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal + "\"],\"write\":[\"" + writeDir + "\",\"" +
                 secretReal + "\"],\"deny\":[\"" + denyPath + "\"]},\"net\":\"none\"}")
    out = os.popen("\"" + bin + "\" --sandbox-os=\"" + denyPolicy + "\" \"" + child + "\" 2>&1")
    assert(out.find("cannot subtract denied paths") >= 0, "fs.deny must fail closed on Linux: " + out)

    execPolicy = real + "/exec.json"
    fs.writeFile(execPolicy,
                 "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal + "\",\"" + real +
                 "\"],\"write\":[\"" + writeDir + "\"]},\"net\":\"none\",\"exec\":[\"/bin/sh\"]}")
    out = os.popen("\"" + bin + "\" --sandbox-os=\"" + execPolicy + "\" \"" + child + "\" 2>&1")
    assert(out.find("cannot express an executable allowlist") >= 0, "exec allowlist must fail closed on Linux: " + out)

    fs.removeTree(scratch)
    fs.removeTree(secretDir)
    if landlockEnabled {
        print("PASS safety sandbox os")
    } else {
        print("SKIP safety sandbox os enforcement: this kernel does not enable the Landlock LSM")
    }
} else if sys.platform == "windows" {
    # AppContainer: the launcher grants the sandbox identity the read/write
    # subtrees and relaunches the interpreter inside the container. The
    # container model is default-deny, so the secret below must be neither
    # readable nor writable, and the deny entry makes the exclusion explicit.
    bin = SysExec()
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch).replace("\\", "/")
    writeDir = real + "/write"
    fs.mkDir(writeDir)
    secretDir = os.mkTmpDir()
    secretReal = fs.realpath(secretDir).replace("\\", "/")
    denyPath = secretReal + "/secret.txt"
    fs.writeFile(denyPath, "secret")
    okPath = writeDir + "/ok.txt"
    roProbePath = dir + "/sandbox_ro_probe.txt"
    policyPath = real + "/policy.json"
    fs.writeFile(policyPath,
                 "{\"version\":1,\"fs\":{\"read\":[\"" + real +
                 "\"],\"write\":[\"" + writeDir + "\"],\"deny\":[\"" + secretReal + "\"]},\"net\":\"none\"}")
    rc = os.system("\"" + bin + "\" --sandbox-os=\"" + policyPath + "\" \"" + child + "\" \"" + okPath + "\" \"" +
                   denyPath + "\" \"" + roProbePath + "\" >\"" + real + "/launch_out.txt\" 2>&1")
    if rc != 0 {
        # The launcher (or the container child) failed: surface its stderr in
        # the assert instead of reducing the failure to an exit code - a
        # filtered-token session fails the grants, and the launcher's
        # fail-closed diagnostic (path, win32 error, remedy) is the useful
        # artifact. Redirect into the scratch dir (parent-owned, unsandboxed).
        detail = fs.exists(real + "/launch_out.txt") ? fs.readFile(real + "/launch_out.txt") : ""
        assert(false, "Windows sandbox child failed: rc=" + str(rc) + ": " + detail)
    }
    assert(fs.exists(okPath), "allowed path was not writable under sandbox")
    report = fs.readFile(okPath)
    assert(report.find("RO-DENIED") >= 0, "application dir must be read-only under sandbox: " + report)
    assert(report.find("DENY-WRITE-BLOCKED") >= 0, "denied path was writable under sandbox: " + report)
    assert(report.find("DENY-READ-BLOCKED") >= 0, "denied path was readable under sandbox: " + report)
    assert(fs.exists(okPath + ".child"), "the sandboxed child could not use the allowed path")
    assert(fs.readFile(denyPath) == "secret", "the sandboxed child wrote the denied path")
    assert(!fs.exists(roProbePath), "the application dir was writable under sandbox")

    # An executable allowlist is not expressible in the container model and
    # must fail closed with the documented diagnostic.
    execPolicy = real + "/exec.json"
    fs.writeFile(execPolicy,
                 "{\"version\":1,\"fs\":{\"read\":[\"" + real +
                 "\"],\"write\":[\"" + writeDir + "\"]},\"net\":\"none\",\"exec\":[\"cmd.exe\"]}")
    out = os.popen("\"" + bin + "\" --sandbox-os=\"" + execPolicy + "\" --code \"print(1)\" 2>&1")
    assert(out.find("cannot express an executable allowlist") >= 0,
           "exec allowlist must fail closed on Windows: " + out)

    fs.removeTree(scratch)
    fs.removeTree(secretDir)
    print("PASS safety sandbox os")
} else {
    print("SKIP safety sandbox on this platform")
}