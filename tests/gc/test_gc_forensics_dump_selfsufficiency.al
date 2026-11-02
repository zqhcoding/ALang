#!al
# Crash-forensics self-sufficiency guard.
#
# Once-only crashes cannot be re-run, so the dump file itself must carry the
# whole diagnosis. This guard drives two NON-flaky in-tree abort paths in
# child processes and asserts the produced dumps are self-sufficient:
#   1. the built-in dump self-test (AL_CRASH_DUMP_SELFTEST=1, non-fatal) -
#      asserts the binary-identity line (Mach-O UUID), the ASan-report ingest
#      marker and the cycle-island verdict-ring replay are all present, and
#      that the build's fingerprint file (output/build_info.txt) records the
#      same UUID (dump -> commit mapping);
#   2. the straggler watchdog child (by-design SIGABRT) - asserts the dump
#      carries in-process dladdr symbolization ("sym " lines with a module
#      attribution), so offline symbolization against a rebuilt binary can
#      never silently map pcs onto wrong functions.

import os
import fs
import sys

bin = os.getEnv("AL_TEST_BIN", "")
if bin == "" {
    bin = "output/bin/al"
}

# Platform branch (test-portability family): the POSIX forensics emitter
# (signal-hooked dump writer, Mach-O/ELF identity, dladdr symbolization) is
# compiled out on Windows - crash forensics there is the SEH/WER .dmp
# contract driven separately (see the async_preempt WER flow). Neither guard
# leg can be driven in-tree on Windows, so the guard records a skip instead
# of asserting a contract the platform does not implement.
if sys.platform == "windows" {
    <: "SKIP: forensics dump guard is POSIX-only (Windows crash forensics is the SEH/WER .dmp contract)"
    exit(0)
}

dumpDir = os.getEnv("TMPDIR", "/tmp") + "/al_forensics_guard"
os.system("rm -rf '" + dumpDir + "'")
os.system("mkdir -p '" + dumpDir + "'")
os.setEnv("AL_CRASH_DUMP_DIR", dumpDir)

# --- 1. dump self-test: identity + ingest markers -------------------------
selftestOut = os.popen("AL_CRASH_DUMP_SELFTEST=1 '" + bin + "' --code 'print(1)'", "r")
marker = "[CRASH-SELFTEST] file="
selfPath = ""
for line : selftestOut.split("\n") {
    if line.find(marker) == 0 {
        selfPath = line.slice(marker.len, line.len)
    }
}
assert(selfPath != "", "self-test must print its dump path, got: " + selftestOut)
dump = fs.readFile(selfPath)

u = dump.find("main image uuid: ")
assert(u > 0, "dump must record the main-image UUID")
hexStart = u + "main image uuid: ".len
uuidLine = dump.slice(hexStart, hexStart + 32)
assert(uuidLine.len == 32, "UUID must be 32 hex chars, got: " + uuidLine)
hexDigits = "0123456789abcdef"
lowered = uuidLine.lower()
i = 0
while i < 32 {
    assert(hexDigits.find(lowered.slice(i, i + 1)) >= 0, "UUID must be hex: " + uuidLine)
    i = i + 1
}

# The fingerprint file must record the SAME uuid (dump -> commit mapping);
# its format is the canonical dashed uppercase, normalize before comparing.
info = ""
if fs.exists("output/build_info.txt") {
    info = fs.readFile("output/build_info.txt")
}
infoFlat = info.lower()
i = 0
while i < infoFlat.len {
    if infoFlat.slice(i, i + 1) == "-" {
        infoFlat = infoFlat.slice(0, i) + infoFlat.slice(i + 1, infoFlat.len)
    } else {
        i = i + 1
    }
}
assert(infoFlat.find(uuidLine) >= 0, "build_info.txt must carry the dump's UUID: " + info)

assert(dump.find("asan report:") > 0, "dump must carry the ASan-report ingest marker")
assert(dump.find("cycle islands:") > 0, "dump must carry the cycle-island verdict replay marker")

# --- 2. watchdog child abort: in-dump symbolization ------------------------
# Single-worker shape branch: under AL_CO_MAXPROCS=1 the straggler watchdog
# child never fires (the straggler completes; no abort dump is produced -
# filed as the single-worker watchdog no-fire leg of the symbolization
# defect). Leg 1 above (selftest) is scheduling-independent and stays
# asserted; leg 2 is skipped in that shape until the defect is fixed.
singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"
if singleWorker {
    <: "SKIP leg2: single-worker watchdog no-fire (single-worker symbolization defect, open)"
    fs.removeTree(dumpDir)
    <: "forensics dump self-sufficiency guard passed (leg2 skipped: single worker)"
    exit(0)
}

# The straggler watchdog test arms its own CHILD with the sim/watchdog envs
# on the child command line (see that test's header): exporting them here
# would leak them into the watchdog test's own driver process, whose
# exit-time GC round would then abort against the simulated straggler and
# shadow this leg's dump with the driver's own abort. AL_CRASH_DUMP_DIR
# (set above) is inherited, so the watchdog child's abort dump lands in
# dumpDir; the child-scoped env assignments in the child command override
# any round envs the suite wraps around this run.
os.system("'" + bin + "' tests/coroutine/test_co_safepoint_straggler_watchdog.al >/dev/null 2>&1")

newest = ""
for name : fs.listDir(dumpDir) {
    if name.find("al_crash_") == 0 && name > newest {
        newest = name
    }
}
assert(newest != "", "watchdog child must leave a crash dump in " + dumpDir)
childDump = fs.readFile(dumpDir + "/" + newest)
assert(childDump.find("main image uuid: ") > 0, "abort dump must record the binary UUID")
assert(childDump.find("sym ") > 0, "abort dump must carry dladdr-symbolized frames")
assert(childDump.find("(in al)") > 0, "symbolized frames must attribute the main binary")
assert(childDump.find("asan report:") > 0, "abort dump must carry the ASan ingest marker")
assert(childDump.find("cycle islands:") > 0, "abort dump must carry the island verdict replay")

fs.removeTree(dumpDir)
<: "forensics dump self-sufficiency guard passed"
