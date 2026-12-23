#!al
# Guard: capability-scan follows transitive imports and emits the versioned
# manifest with normalized relative paths, native module candidates and
# missing-dependency diagnostics.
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

bin = SysExec()
scratch = os.mkTmpDir()
helper = scratch + "/helper.al"
app = scratch + "/app.al"
fs.writeFile(helper, "import fs\nfunction ReadIt(p) {\n  return fs.readFile(p)\n}\n")
fs.writeFile(app, "import helper\nimport missing_mod\nhelper.ReadIt(\"/tmp/x\")\n")

stderrDiscard = sys.platform == "windows" ? " 2>NUL" : " 2>/dev/null"
out = os.popen("\"" + bin + "\" --capability-scan \"" + app + "\"" + stderrDiscard)
assert(out.find("\"schemaVersion\":1") >= 0, "missing schemaVersion: " + out)
assert(out.find("\"capabilities\"") >= 0, "missing capabilities: " + out)
assert(out.find("\"fs.read\"") >= 0, "transitive fs.read missing: " + out)
assert(out.find("\"file\":\"helper.al\"") >= 0, "relative file field missing: " + out)
assert(out.find("\"line\":3") >= 0, "source line missing: " + out)
assert(out.find("\"complete\":false") >= 0, "missing dependency must mark incomplete: " + out)
assert(out.find("missing_mod") >= 0, "missing dependency diagnostic absent: " + out)
assert(out.find(scratch) < 0, "manifest must not leak absolute host paths: " + out)
print("PASS cli capability scan schema")
