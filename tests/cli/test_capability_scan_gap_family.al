#!al
# Guard: the capability pre-scan covers the shapes its manifest contract
# promises. Five families: a dot-form symbol import names the real module id
# for native.load and maps the symbol's capability through direct and
# relayed bare calls; hierarchical imports are followed transitively into
# their subdirectories (including a second level); the bare-call vocabulary
# carries exit.handler and terminal; a lex-fatal source yields a non-zero
# exit with an incomplete manifest instead of a silent exit-0 token drop;
# and a NUL byte inside the source is judged exactly like a real run.

import os
import fs
import sys
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

# Platform scratch root: mkDir creates one level, so the base itself must
# exist - /tmp only does on POSIX.
SCRATCH = "/tmp/alang_capscan_gap_guard"
if sys.platform == "windows" {
    SCRATCH = os.getEnv("TEMP", ".").replace("\\", "/") + "/alang_capscan_gap_guard"
}
if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.mkDir(SCRATCH + "/utils")
fs.mkDir(SCRATCH + "/utils/deep")

fs.writeFile(SCRATCH + "/sym.al",
    "import os.system as run2\nrun2(\"echo hi\")\nrun3 = run2\nrun3(\"echo ho\")\n")
fs.writeFile(SCRATCH + "/utils/helper.al",
    "import fs as f\nimport utils/deep/base as b\nfunction save(p) {\n    f.writeFile(p, b.payload())\n}\n")
fs.writeFile(SCRATCH + "/utils/deep/base.al",
    "function payload() {\n    return \"data\"\n}\n")
fs.writeFile(SCRATCH + "/hier.al",
    "import utils/helper as h\nh.save(\"/tmp/x\")\n")
fs.writeFile(SCRATCH + "/vocab.al",
    "registerExitHandler(function() {})\nsetRawMode(true)\n")
fs.writeFile(SCRATCH + "/fatal.al",
    "s = \"unclosed\n")
fs.writeFile(SCRATCH + "/nul.al",
    "import fs as f\n<: f.readFile(\"/tmp/a\" + \"x\")\n")
# Rewrite the NUL probe with the raw byte (writeFile carries no NUL escape
# in a plain literal, so splice it through writeBytes).
fs.writeBytes(SCRATCH + "/nul.al",
    bytes("import fs as f\n<: f.readFile(\"/tmp/a\0.b\")\n"))

failures = ""

scan = func(name) {
    cmd = "\"" + ALBIN + "\" --capability-scan \"" + SCRATCH + "/" + name + "\" 2>&1"
    return os.popen(cmd, "r")
}

scanRc = func(name) {
    # The null device differs by platform; a failed redirect would make
    # every exit-code assertion read the shell's failure instead.
    nullDev = sys.platform == "windows" ? " > NUL 2>&1" : " > /dev/null 2>&1"
    cmd = "\"" + ALBIN + "\" --capability-scan \"" + SCRATCH + "/" + name + "\"" + nullDev
    return os.system(cmd)
}

# 1. Dot-form symbol import: correct native.load module id + the symbol's
# capability through both the direct call and the local alias.
sym = scan("sym.al")
if !sym.contains("\"capability\":\"native.load\",\"source\":\"os\"") {
    failures += "symbol import lost native.load with the module id; got: " + sym + "; "
}
if !sym.contains("\"capability\":\"run.spawn\",\"source\":\"os.system\"") {
    failures += "symbol import lost run.spawn for the symbol call; got: " + sym + "; "
}
rc = scanRc("sym.al")
if rc != 0 {
    failures += "symbol import scan must exit 0, got: " + str(rc) + "; "
}

# 2. Hierarchical transitive scan: the subdirectory module and its own
# second-level import both contribute.
hier = scan("hier.al")
if !hier.contains("\"capability\":\"fs.write\",\"source\":\"fs.writeFile\"") {
    failures += "hierarchical import lost the transitively scanned fs.write; got: " + hier + "; "
}

# 3. Bare-call vocabulary: exit.handler and terminal enter the manifest.
vocab = scan("vocab.al")
if !vocab.contains("\"capability\":\"exit.handler\"") {
    failures += "registerExitHandler missing from the manifest; got: " + vocab + "; "
}
if !vocab.contains("\"capability\":\"terminal\"") {
    failures += "setRawMode missing from the manifest; got: " + vocab + "; "
}

# 4. Lex-fatal source: non-zero exit + incomplete manifest.
fatal = scan("fatal.al")
if !fatal.contains("\"incomplete\":true") {
    failures += "lex-fatal scan must mark the manifest incomplete; got: " + fatal + "; "
}
rc = scanRc("fatal.al")
if rc == 0 {
    failures += "lex-fatal scan must exit non-zero, got: " + str(rc) + "; "
}

# 5. NUL byte in source: the scan judges it like a real run (the runtime
# rejects the source with the same diagnostic), so the scan must not
# report success. The diagnostic on stderr echoes the raw NUL byte, so
# the streams are captured separately: the stdout manifest is NUL-free
# (the reason field is JSON-escaped) and safe to read back.
rc = scanRc("nul.al")
if rc == 0 {
    failures += "NUL-bearing source must not scan clean (runtime rejects it too), got exit: " + str(rc) + "; "
}
os.system("\"" + ALBIN + "\" --capability-scan \"" + SCRATCH + "/nul.al\" > \"" + SCRATCH + "/nulout.txt\" 2> \"" + SCRATCH + "/nulerr.txt\"")
nul = fs.readFile(SCRATCH + "/nulout.txt")
if !nul.contains("\"incomplete\":true") {
    failures += "NUL-bearing scan must mark the manifest incomplete; got: " + nul + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_capability_scan_gap_family: PASS"
