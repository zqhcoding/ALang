#!al
# Guard: the capability pre-scan keeps its superset promise for calls the
# token scan cannot attribute precisely. A module relayed through a local
# variable (m = f; m.op(path)) used to produce an empty manifest, which a
# host would read as "needs no capability" while the script performs fs
# reads at runtime. Now the scan resolves the relayed receiver and, when a
# member name cannot be mapped, counts the module's whole vocabulary.
# Precisely mappable calls keep their exact entries, and ordinary object
# calls in scripts without gated imports still produce an empty manifest.
import os
import fs
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_capscan_guard"
if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)

# A gate-carrying script whose module call is visible at token level.
fs.writeFile(SCRATCH + "/visible.al", "import fs as f\n<: f.readFile(\"/etc/hostname\")\n")
# The relayed form: receiver assigned from the import binding, member name
# chosen at runtime.
fs.writeFile(SCRATCH + "/hidden.al", "import fs as f\nm = f\nop = \"readFile\"\npath = \"/etc/hostname\"\n<: m.op(path)\n")
# No gated imports: ordinary object calls must not widen the manifest.
fs.writeFile(SCRATCH + "/plain.al", "s = \"abc\"\n<: s.contains(\"b\")\n")

failures = ""

scan = func(name) {
    cmd = "\"" + ALBIN + "\" --capability-scan \"" + SCRATCH + "/" + name + "\" 2>&1"
    return os.popen(cmd, "r")
}

visible = scan("visible.al")
if !visible.contains("\"capability\":\"fs.read\"") || !visible.contains("\"source\":\"fs.readFile\"") {
    failures += "visible form lost its precise entry; got: " + visible + "; "
}

hidden = scan("hidden.al")
if !hidden.contains("\"capability\":\"fs.read\"") {
    failures += "relayed form missing fs.read; got: " + hidden + "; "
}
if !hidden.contains("\"capability\":\"fs.write\"") {
    failures += "relayed form missing the fs.write superset entry; got: " + hidden + "; "
}
if !hidden.contains("\"dynamic-dispatch\"") {
    failures += "relayed dynamic member call must carry a dynamic-dispatch risk; got: " + hidden + "; "
}

plain = scan("plain.al")
if !plain.contains("\"capabilities\":[]") {
    failures += "ungated script widened the manifest; got: " + plain + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_capability_scan_dynamic_dispatch: PASS"
