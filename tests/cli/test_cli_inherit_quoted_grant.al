#!al
# Guard: a grant whose path contains spaces survives the inherited policy
# channel. The governed run publishes its options as whitespace-separated
# text, so it quotes such a value, and the nested interpreter reads it back
# as one token: the nested run may write inside the granted directory, may
# not write outside it, and its capability query sees the same grant.
import fs
import os
import path
import sys

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
parent = dir + "/inherit_quote_parent.al"
child = dir + "/inherit_quote_child.al"
scratch = fs.realpath(os.mkTmpDir())
granted = scratch + "/grant dir"
outside = scratch + "/outside"
fs.mkDir(granted)
fs.mkDir(outside)
target = granted + "/nested.txt"
denied = outside + "/nested.txt"
report = granted + "/report.txt"
rule = "al"
if sys.platform == "windows" {
    rule = "al.exe"
}

h = os.spawnProcess(bin, ["--permission", "--allow-fs-read=" + scratch, "--allow-fs-write=" + granted,
                          "--allow-run=" + rule, parent, child, target, denied, report])
rc = h.wait()
assert(rc == 0, "governed parent must finish cleanly; rc=" + str(rc))
assert(fs.exists(report), "nested run wrote no report into the granted directory: " + granted)
text = fs.readFile(report)
assert(text.find("QUERY-GRANTED") >= 0, "nested run does not see the granted path: " + text)
assert(text.find("QUERY-OUTSIDE-DENIED") >= 0, "nested run grants a path outside the grant: " + text)
assert(text.find("WRITE-OK") >= 0, "nested run could not write inside the granted path: " + text)
assert(text.find("OUTSIDE-DENIED") >= 0, "nested run wrote outside the granted path: " + text)
assert(fs.exists(target), "nested write inside the granted path left no file")
assert(!fs.exists(denied), "nested write outside the granted path left a file")

# The AL_OPTIONS channel reads the same quoted form.
fs.removeFile(report)
os.setEnv("AL_OPTIONS", "--permission \"--allow-fs-write=" + granted + "\" --allow-fs-read=" + scratch)
h = os.spawnProcess(bin, [child, target, denied, report])
rc = h.wait()
os.unsetEnv("AL_OPTIONS")
assert(rc == 0, "a quoted AL_OPTIONS grant must run the script; rc=" + str(rc))
text = fs.readFile(report)
assert(text.find("QUERY-GRANTED") >= 0 && text.find("WRITE-OK") >= 0, "quoted AL_OPTIONS grant not applied: " + text)
assert(text.find("OUTSIDE-DENIED") >= 0, "AL_OPTIONS grant leaked outside the quoted path: " + text)

# A quote that never closes is a malformed channel: the run is refused and
# the script does not execute.
fs.removeFile(report)
os.setEnv("AL_OPTIONS", "--permission \"--allow-fs-write=" + granted)
h = os.spawnProcess(bin, [child, target, denied, report])
rc = h.wait()
os.unsetEnv("AL_OPTIONS")
assert(rc != 0, "an unterminated quoted option must refuse the run")
assert(!fs.exists(report), "a refused run must not execute the script")
fs.removeTree(scratch)
print("PASS cli inherited channel quoted grant")
