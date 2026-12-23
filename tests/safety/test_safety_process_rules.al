#!al
# Guard: restricted spawn executable rules, explicit spawnProcess and
# managed-child reach of os.kill.
import os
import sys
import path

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

if sys.platform == "windows" {
    print("SKIP safety process rules on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/process_rule_child.al"
    rc = os.system("\"" + bin + "\" --permission --allow-run=/bin/echo \"" + child + "\" allow >/dev/null 2>&1")
    assert(rc == 0, "allowed executable was rejected: " + str(rc))
    out = os.popen("\"" + bin + "\" --permission --allow-run=/bin/sh \"" + child + "\" deny 2>&1")
    assert(out.find("DENY-OK") >= 0, "disallowed executable must raise CapabilityError: " + out)
    rc2 = os.system("\"" + bin + "\" --permission --allow-run=/bin/sh \"" + child + "\" deny >/dev/null 2>&1")
    assert(rc2 == 0, "handled CapabilityError run should exit 0, got " + str(rc2))
    rc3 = os.system("\"" + bin + "\" --permission --allow-run=/bin/sh \"" + child + "\" kill >/dev/null 2>&1")
    assert(rc3 == 0, "kill of self must be refused with CapabilityError, got " + str(rc3))
    # Legacy bare --allow-run stays compatible.
    rc4 = os.system("\"" + bin + "\" --permission --allow-run \"" + child + "\" allow >/dev/null 2>&1")
    assert(rc4 == 0, "legacy bare --allow-run regressed: " + str(rc4))
    print("PASS safety process rules")
}
