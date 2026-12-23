#!al
# Guard: locked policy ignores AL_OPTIONS grants; ignore-options-env does the
# same; default merge semantics stay unchanged.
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

if sys.platform == "windows" {
    print("SKIP safety policy lock on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/lock_child.al"
    scratch = os.mkTmpDir()
    out = scratch + "/out.txt"
    prev = os.getEnv("AL_OPTIONS", "")
    os.setEnv("AL_OPTIONS", "--permission --allow-fs=" + scratch)

    rc1 = os.system("\"" + bin + "\" --policy-locked --permission \"" + child + "\" \"" + out +
                    "\" >/dev/null 2>&1")
    assert(rc1 != 0, "policy locked run must deny AL_OPTIONS grant")
    assert(!fs.exists(out), "locked run wrote through env grant")

    rc2 = os.system("\"" + bin + "\" --ignore-options-env --permission --allow-fs=" + scratch + " \"" + child +
                    "\" \"" + out + "\" >/dev/null 2>&1")
    assert(rc2 == 0, "ignore-options-env with explicit grant failed: " + str(rc2))
    assert(fs.exists(out), "explicit grant did not produce output")

    fs.removeFile(out)
    rc3 = os.system("\"" + bin + "\" --permission \"" + child + "\" \"" + out + "\" >/dev/null 2>&1")
    assert(rc3 == 0, "default AL_OPTIONS merge semantics changed: " + str(rc3))
    assert(fs.exists(out), "default env merge did not grant fs write")

    if prev == "" {
        os.unsetEnv("AL_OPTIONS")
    } else {
        os.setEnv("AL_OPTIONS", prev)
    }
    print("PASS safety policy lock")
}
