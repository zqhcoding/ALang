#!al
# Pins for the extern scope warnings and their switches, driven through child
# processes so env suppression is observable:
# 1. the extern warning fires: warning present, creation still works, exit 0
#   2. AL_WARN_SUPPRESS=1 silences the warning
# 3. a name bound at module level after the extern site resolves
#      normally (single-pass compiler must not flag it)
# 4. extern after a local assignment warns and does not rebind
# 5. reading the outer name before extern does not warn

import os
import fs
import sys

# cmd.exe rejects both the bare "output/bin/al" name and the "ENV=1 prefix"
# env syntax; pick the platform exe name and use setEnv/unsetEnv instead.
ALBIN = void
ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

# Temp scratch: POSIX /tmp does not exist on Windows.
tmpDir = os.getEnv("TMPDIR", void)
if tmpDir == void { tmpDir = os.getEnv("TEMP", void) }
if tmpDir == void { tmpDir = "/tmp" }

WARN_MSG = "warning: extern 'fresh_name' resolves to no outer variable"

CASE_WARN = tmpDir + "/al_extern_warn_case.al"
CASE_SILENT = tmpDir + "/al_extern_silent_case.al"
CASE_LATER = tmpDir + "/al_extern_later_case.al"
CASE_LATE_DECL = tmpDir + "/al_extern_late_decl_case.al"
CASE_READ_FIRST = tmpDir + "/al_extern_read_first_case.al"

# Case 1: unknown name -> warning + creation, exit code 0
caseWarn = "#!al\n"
caseWarn = caseWarn + "function Make() {\n"
caseWarn = caseWarn + "    extern fresh_name\n"
caseWarn = caseWarn + "    fresh_name = 7\n"
caseWarn = caseWarn + "    return fresh_name\n"
caseWarn = caseWarn + "}\n"
caseWarn = caseWarn + "assert(Make() == 7, \"creation works\")\n"
caseWarn = caseWarn + "assert(fresh_name == 7, \"global visible\")\n"
fs.writeFile(CASE_WARN, caseWarn)

# os.popen returns the child's stdout text; a non-zero child exit raises
# ProcessError, so a plain call returning output already proves exit code 0.
textWarn = void
try {
    textWarn = os.popen(ALBIN + " " + CASE_WARN + " 2>&1", "r")
} catch e {
    assert(false, "case1: child must exit 0, got: " + str(e))
}
assert(textWarn.find(WARN_MSG) != -1, "case1: warning missing, got: " + textWarn)

# Case 1b (bytecode-cache replay pin): the second run of the same file hits
# the .alc cache written by the first run - the stored compile diagnostics
# must be replayed so a cached run stays observably identical to the fresh
# one. Without replay this case fails exactly like the suite's
# single-worker round did (cache left by the main round).
textWarnCached = void
try {
    textWarnCached = os.popen(ALBIN + " " + CASE_WARN + " 2>&1", "r")
} catch e {
    assert(false, "case1b: child must exit 0, got: " + str(e))
}
assert(textWarnCached.find(WARN_MSG) != -1, "case1b: replayed warning missing on cache hit, got: " + textWarnCached)

# Case 2: same program, AL_WARN_SUPPRESS=1 silences the warning (set in this
# process so the child inherits it; cmd.exe has no "ENV=1 prefix" syntax).
fs.writeFile(CASE_SILENT, caseWarn)

os.setEnv("AL_WARN_SUPPRESS", "1")
textSilent = void
try {
    textSilent = os.popen(ALBIN + " " + CASE_SILENT + " 2>&1", "r")
} catch e {
    os.unsetEnv("AL_WARN_SUPPRESS")
    assert(false, "case2: child must exit 0, got: " + str(e))
}
os.unsetEnv("AL_WARN_SUPPRESS")
assert(textSilent.find(WARN_MSG) == -1, "case2: AL_WARN_SUPPRESS=1 must silence, got: " + textSilent)

# Case 3: the extern name is bound at module level AFTER the function --
# legal single-pass scenario, no warning, write reaches the global
caseLater = "#!al\n"
caseLater = caseLater + "function SetG() {\n"
caseLater = caseLater + "    extern gLater\n"
caseLater = caseLater + "    gLater = 5\n"
caseLater = caseLater + "}\n"
caseLater = caseLater + "gLater = 0\n"
caseLater = caseLater + "SetG()\n"
caseLater = caseLater + "assert(gLater == 5, \"later-declared global write works\")\n"
fs.writeFile(CASE_LATER, caseLater)

textLater = void
try {
    textLater = os.popen(ALBIN + " " + CASE_LATER + " 2>&1", "r")
} catch e {
    assert(false, "case3: child must exit 0, got: " + str(e))
}
assert(textLater.find("warning:") == -1, "case3: later-declared global must not warn, got: " + textLater)

# Case 4: extern declared after a local assignment does not
# rebind -- writes keep targeting the local and a warning points at the
# declaration. Reads of the outer name before the declaration are fine.
caseLateDecl = "#!al\n"
caseLateDecl = caseLateDecl + "x = 10\n"
caseLateDecl = caseLateDecl + "function Buggy() {\n"
caseLateDecl = caseLateDecl + "    x = 99\n"
caseLateDecl = caseLateDecl + "    extern x\n"
caseLateDecl = caseLateDecl + "    x = 88\n"
caseLateDecl = caseLateDecl + "    return x\n"
caseLateDecl = caseLateDecl + "}\n"
caseLateDecl = caseLateDecl + "assert(Buggy() == 88, \"writes keep targeting the local\")\n"
caseLateDecl = caseLateDecl + "assert(x == 10, \"outer variable untouched\")\n"
fs.writeFile(CASE_LATE_DECL, caseLateDecl)

LATE_DECL_MSG = "warning: extern 'x' declared after a local assignment"

textLateDecl = void
try {
    textLateDecl = os.popen(ALBIN + " " + CASE_LATE_DECL + " 2>&1", "r")
} catch e {
    assert(false, "case4: child must exit 0, got: " + str(e))
}
assert(textLateDecl.find(LATE_DECL_MSG) != -1, "case4: late-declaration warning missing, got: " + textLateDecl)

# Case 5: reading the outer name before extern is NOT a local
# assignment -- the declaration rebinds normally and must not warn.
caseReadFirst = "#!al\n"
caseReadFirst = caseReadFirst + "g = 5\n"
caseReadFirst = caseReadFirst + "function f() {\n"
caseReadFirst = caseReadFirst + "    v = g\n"
caseReadFirst = caseReadFirst + "    extern g\n"
caseReadFirst = caseReadFirst + "    g = 1\n"
caseReadFirst = caseReadFirst + "    return g + v\n"
caseReadFirst = caseReadFirst + "}\n"
caseReadFirst = caseReadFirst + "assert(f() == 6, \"extern after a read rebinds\")\n"
caseReadFirst = caseReadFirst + "assert(g == 1, \"outer updated through extern\")\n"
fs.writeFile(CASE_READ_FIRST, caseReadFirst)

textReadFirst = void
try {
    textReadFirst = os.popen(ALBIN + " " + CASE_READ_FIRST + " 2>&1", "r")
} catch e {
    assert(false, "case5: child must exit 0, got: " + str(e))
}
assert(textReadFirst.find("warning:") == -1, "case5: read-then-extern must not warn, got: " + textReadFirst)

<: "PASS: extern warning pins"
