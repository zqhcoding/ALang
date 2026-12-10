#!al
# Guard: the governance consistency contracts. Three families:
# a gated sys.exit bypasses user catch exactly like exit() (the script
# cannot intercept termination under the gate); the --no-eval solo gate
# denies only eval while every resource door stays open (protective signal
# enable and fs writes run without grants); and the native.load query honors
# the per-module whitelist, with --no-native revocation winning over grants.
import os
import fs
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_governance_contracts"
NULDEV = " > /dev/null 2>&1"
if sys.platform == "windows" {
    SCRATCH = os.getEnv("TEMP", ".") + "\\alang_governance_contracts"
    NULDEV = " > NUL 2>&1"
}
if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)

fs.writeFile(SCRATCH + "/exit_sys.al",
    "import sys\ntry {\n    sys.exit(2)\n} catch e {\n    <: \"CAUGHT\"\n}\n<: \"REACHED\"\n")
fs.writeFile(SCRATCH + "/exit_plain.al",
    "try {\n    exit(3)\n} catch e {\n    <: \"CAUGHT\"\n}\n<: \"REACHED\"\n")
fs.writeFile(SCRATCH + "/solo.al",
    "import signal\nimport sys\nimport capability\nimport fs\ntry {\n    eval(\"1 + 1\")\n    <: \"EVAL-RAN\"\n} catch e {\n    <: \"EVAL-DENIED:\" + e.message\n}\n# POSIX consoles deliver SIGTERM; Windows consoles cannot wait on it.\ntry {\n    signal.enableSignals([\"SIGTERM\"])\n    <: \"SIGNAL-OK\"\n} catch e {\n    if sys.platform == \"windows\" && e.message.contains(\"cannot be\") {\n        <: \"SIGNAL-OK-PLATFORM-SKIP\"\n    } else {\n        <: \"SIGNAL-ERR:\" + e.message\n    }\n}\n# Forward slashes in the embedded literal: a backslash Windows path would\n# parse as escape sequences inside the child's string literal.\nfs.writeFile(\"" + SCRATCH.replace("\\", "/") + "/solo_out.txt\", \"written\")\n<: \"FS-OK\"\n")
fs.writeFile(SCRATCH + "/native_query.al",
    "import capability\nimport fs\n<: \"q-fs:\" + str(capability.query(\"native.load\", \"fs\"))\n<: \"q-json:\" + str(capability.query(\"native.load\", \"json\"))\n")
fs.writeFile(SCRATCH + "/native_deny.al",
    "import fs\nimport json\n<: \"json-imported\"\n")
fs.writeFile(SCRATCH + "/native_revoked.al",
    "try {\n    import capability\n    <: \"capability-imported\"\n} catch e {\n    <: \"capability-denied:\" + e.message\n}\ntry {\n    import fs\n    <: \"fs-imported\"\n} catch e {\n    <: \"fs-denied:\" + e.message\n}\n")

failures = ""
run = func(flags, file) {
    return os.popen("\"" + ALBIN + "\" " + flags + " \"" + SCRATCH + "/" + file + "\" 2>&1")
}
runRc = func(flags, file) {
    return os.system("\"" + ALBIN + "\" " + flags + " \"" + SCRATCH + "/" + file + "\"" + NULDEV)
}

# 1. Terminating exits bypass user catch under the gate.
rc = runRc("--permission", "exit_sys.al")
out = run("--permission", "exit_sys.al")
if rc != 2 {
    failures += "gated sys.exit must terminate with its own code 2, got: " + str(rc) + "; "
}
if out.contains("CAUGHT") || out.contains("REACHED") {
    failures += "gated sys.exit must bypass user catch; got: " + out + "; "
}
rc = runRc("--permission", "exit_plain.al")
out = run("--permission", "exit_plain.al")
if rc != 3 {
    failures += "gated exit() must terminate with its own code 3, got: " + str(rc) + "; "
}
if out.contains("CAUGHT") || out.contains("REACHED") {
    failures += "gated exit() must bypass user catch; got: " + out + "; "
}

# 2. --no-eval solo mode: eval denied, resource doors open.
out = run("--no-eval", "solo.al")
if !out.contains("EVAL-DENIED") {
    failures += "the solo gate must deny eval; got: " + out + "; "
}
if out.contains("EVAL-RAN") {
    failures += "the solo gate must not run eval; got: " + out + "; "
}
if !out.contains("SIGNAL-OK") {
    failures += "the solo gate must keep the signal door open (protective enable included); got: " + out + "; "
}
if !out.contains("FS-OK") {
    failures += "the solo gate must keep the fs door open; got: " + out + "; "
}

# 3. native.load follows the whitelist; revocation wins over every grant.
out = run("--permission --allow-native=fs --allow-native=capability", "native_query.al")
if !out.contains("q-fs:true") {
    failures += "the whitelisted module must query true; got: " + out + "; "
}
if !out.contains("q-json:false") {
    failures += "the unlisted module must query false; got: " + out + "; "
}
out = run("--permission --allow-native=fs", "native_deny.al")
if out.contains("json-imported") || !out.contains("CapabilityError") {
    failures += "the unlisted native import must deny while fs stays allowed; got: " + out + "; "
}
out = run("--permission --no-native --allow-native=fs", "native_revoked.al")
if out.contains("capability-imported") || !out.contains("capability-denied") {
    failures += "revocation must deny the capability module itself; got: " + out + "; "
}
if out.contains("fs-imported") || !out.contains("fs-denied") {
    failures += "revocation must deny the load despite its grant; got: " + out + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "PASS governance consistency contracts"
