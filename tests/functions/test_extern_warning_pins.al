#!al
# Pins for the spec 6.7 extern-creates-global warning and its switches,
# driven through child processes so env suppression is observable:
#   1. warned site: warning present on stdout, creation still works, exit 0
#   2. AL_NOWARN=1 silences the warning
#   3. a name bound at module level after the extern site resolves normally
#      (single-pass compiler must not flag it)

import os
import fs

ALBIN = os.getEnv("AL_BIN", "output/bin/al")

WARN_MSG = "warning: extern 'fresh_name' resolves to no outer variable"

CASE_WARN = "/tmp/al_extern_warn_case.al"
CASE_SILENT = "/tmp/al_extern_silent_case.al"
CASE_LATER = "/tmp/al_extern_later_case.al"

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

# Case 2: same program, AL_NOWARN=1 silences the warning
fs.writeFile(CASE_SILENT, caseWarn)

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

# os.popen returns the child's stdout text; a non-zero child exit raises
# ProcessError, so a plain call returning output already proves exit code 0.
try {
    textWarn = os.popen(ALBIN + " " + CASE_WARN, "r")
} catch e {
    assert(false, "case1: child must exit 0, got: " + str(e))
}
assert(textWarn.find(WARN_MSG) != -1, "case1: warning missing, got: " + textWarn)

try {
    textSilent = os.popen("AL_NOWARN=1 " + ALBIN + " " + CASE_SILENT, "r")
} catch e {
    assert(false, "case2: child must exit 0, got: " + str(e))
}
assert(textSilent.find(WARN_MSG) == -1, "case2: AL_NOWARN=1 must silence, got: " + textSilent)

try {
    textLater = os.popen(ALBIN + " " + CASE_LATER, "r")
} catch e {
    assert(false, "case3: child must exit 0, got: " + str(e))
}
assert(textLater.find("warning:") == -1, "case3: later-declared global must not warn, got: " + textLater)

<: "PASS: extern global-creation warning pins"
