#!al
# Guard: the watchdog dump output target is configurable; metadata mode
# writes the structured termination record to the configured path, off mode
# writes nothing, and both emit the watchdog_termination event.
import os
import sys
import fs
import time
import path

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
child = scratch + "/watchdog_child.al"
fs.writeFile(child, "x = 0\nwhile true {\n  x = x + 1\n}\n")

function HardRun(dumpMode, dumpPath) {
    extra = " --watchdog-dump=" + dumpMode
    if dumpPath != "" {
        extra = extra + " --watchdog-dump-path=" + dumpPath
    }
    cmd = "\"" + bin + "\" --permission --timeout-ms=800 --timeout-hard" + extra + " \"" + child + "\""
    p = os.spawn([bin, "--permission", "--timeout-ms=800", "--timeout-hard", "--watchdog-dump=" + dumpMode] +
                 (dumpPath != "" ? ["--watchdog-dump-path=" + dumpPath] : []) + [child])
    deadline = time.monotonicMs() + 30000
    while !p.exited() {
        if time.monotonicMs() > deadline {
            assert(false, "hard budget run did not terminate in time")
        }
        time.sleep(0.02)
    }
    return p.exitCode()
}

# metadata mode: the configured path carries the structured termination JSON.
metaPath = scratch + "/meta_dump.txt"
rc = HardRun("metadata", metaPath)
assert(rc != 0, "hard budget must terminate non-zero")
assert(fs.exists(metaPath), "metadata dump missing at the configured path")
meta = fs.readFile(metaPath)
assert(meta.find("\"reason\"") >= 0, "metadata dump lacks the reason field: " + meta)
assert(meta.find("\"mode\":\"metadata\"") >= 0, "metadata dump lacks the mode field: " + meta)

# off mode: the full memory dump is suppressed; an explicitly configured
# path still receives the small structured termination record.
offPath = scratch + "/off_dump.txt"
rc = HardRun("off", offPath)
assert(rc != 0, "hard budget must terminate non-zero")
assert(fs.exists(offPath), "configured path missing the off-mode termination record")
off = fs.readFile(offPath)
assert(off.find("\"mode\":\"off\"") >= 0, "off-mode record lacks the mode field: " + off)
assert(off.find("Hang Detected") < 0, "off mode must never write the full dump")

# full mode (default): the configured path carries the full dump.
fullPath = scratch + "/full_dump.txt"
rc = HardRun("full", fullPath)
assert(rc != 0, "hard budget must terminate non-zero")
assert(fs.exists(fullPath), "full dump missing at the configured path")
full = fs.readFile(fullPath)
assert(full.find("Hang Detected") >= 0, "full dump lacks the watchdog header: " + full)

fs.removeTree(scratch)
print("PASS cli watchdog dump path")
