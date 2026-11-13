#!al
# Crash-forensics plumbing guard: AL_CRASH_DUMP_SELFTEST=1 must run the full
# emitter chain non-fatally at startup (report header incl. the mode-defining
# env echo, fault-address dump, slab op / thread-cache / bucket state, GC
# round ring, VM frame snapshot, event-loop state) and leave a timestamped
# dump file under the crash dir (TMPDIR/alang_crash, AL_CRASH_DUMP_DIR
# overrides). These are the same sections the SEGV/abort handlers emit at a
# real crash, so a green run here proves the offline-evidence path works end
# to end: a downstream app that does not redirect stderr still leaves the
# report on disk.

import os
import sys
import fs

if sys.platform == "windows" {
    <: "SKIP: windows uses the SEH minidump reporter (.dmp)\n"
    exit(0)
}

TMP = os.getEnv("TMPDIR")
if TMP == void || TMP == "" {
    TMP = "/tmp"
}

childPath = TMP + "/al_crash_selftest_child.al"
fs.writeFile(childPath, "print(\"child-ok\")\n")

# The mode-env echo must surface the collector selector verbatim: a fail-fast
# guiding abort (unknown AL_GC_MODE, collector-less build requesting
# cycle/full) lands in the dump as a bare direct-abort whose stderr message
# is lost - the echoed env line is the fact that separates a deliberate
# guiding abort from a real crash at triage time. Set a known value for the
# child so the dump line is assertable.
os.setEnv("AL_GC_MODE", "cycle")
os.setEnv("AL_CRASH_DUMP_SELFTEST", "1")
out = os.popen(sys.executable + " " + childPath, "r")
os.unsetEnv("AL_CRASH_DUMP_SELFTEST")
os.unsetEnv("AL_GC_MODE")

assert(out.find("child-ok") >= 0, "child did not run: " + out)
assert(out.find("[CRASH-SELFTEST] file=") >= 0, "selftest did not report the dump path: " + out)

dumpPath = ""
prefix = "[CRASH-SELFTEST] file="
for line : out.split("\n") {
    if line.find(prefix) == 0 {
        dumpPath = line.trim().slice(prefix.len)
    }
}
assert(dumpPath != "", "no dump path parsed from: " + out)
assert(fs.exists(dumpPath), "dump file missing: " + dumpPath)

report = fs.readFile(dumpPath)
for marker : ["why: selftest", "created: ", "env: AL_GC_MODE='cycle'", "collectors=", "fault addr: 0x", "mem around fault",
              "slab ops (last 16", "thread cache lens:", "slab trap:", "gc rounds:", "slab busts:", "vm frame:",
              "dispatching timer:", "dump file: ", "dead-object holder scan for victim=", "holder scan done"] {
    assert(report.find(marker) >= 0, "dump file missing marker '" + marker + "':\n" + report)
}

# The temp file belongs to this run only; the startup pruner owns the dir.
fs.removeFile(dumpPath)

<: "PASS test_gc_crash_dump_selftest\n"
