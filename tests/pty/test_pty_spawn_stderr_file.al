#!al
# Guard: pty.spawn stderrFile redirection. The child's descriptor 2 opens the
# given file (create if missing, append) while stdin/stdout stay on the pseudo
# terminal: stderr bytes never reach the pty stream and vice versa, an
# --event-fd=2 runtime event stream lands in the file, failures to open the
# file raise a typed error before any child runs, and os.spawnProcess rejects
# the pty-only key instead of silently dropping it.
import fs
import os
import path
import pty
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
errPath = scratch + "/stderr.log"

posixCmd = ["/bin/sh", "-c", "echo PTYOUT-MARK; echo PTYERR-MARK >&2"]
winCmd = ["cmd.exe", "/c", "echo PTYOUT-MARK & echo PTYERR-MARK 1>&2"]
childCmd = sys.platform == "windows" ? winCmd : posixCmd

function ReadUntilMark(p, mark, chunks) {
    out = ""
    for i : range(chunks) {
        chunk = p.read(300)
        out = out + chunk
        if out.find(mark) >= 0 {
            break
        }
    }
    return out
}

# close() terminates the child. The fixtures write their stdout marker
# before their stderr marker, so a close taken right after the stdout
# marker races the child's stderr write and under load cut it off (observed
# as a missing stderr marker). Every section therefore waits for the stderr
# marker it expects before closing the pty: the assertion then judges the
# redirection contract, not a scheduling race.
function WaitErrMarkers(path, mark, want) {
    content = ""
    for i : range(240) {
        content = fs.readFile(path)
        if content.split(mark).len - 1 >= want {
            break
        }
        time.sleep(0.05)
    }
    return content
}

# 1) stderr goes to the file, stdout stays on the pty.
p = pty.spawn(childCmd, 24, 80, {"stderrFile": errPath})
out = ReadUntilMark(p, "PTYOUT-MARK", 80)
content = WaitErrMarkers(errPath, "PTYERR-MARK", 1)
p.close()
assert(out.find("PTYOUT-MARK") >= 0, "pty stream must carry the stdout marker: " + out)
assert(out.find("PTYERR-MARK") < 0, "pty stream must not carry stderr bytes: " + out)
assert(content.find("PTYERR-MARK") >= 0, "stderr file must carry the stderr marker: " + content)
assert(content.find("PTYOUT-MARK") < 0, "stderr file must not carry stdout bytes: " + content)

# 2) Append semantics: a second spawn adds to the same file.
p2 = pty.spawn(childCmd, 24, 80, {"stderrFile": errPath})
ReadUntilMark(p2, "PTYOUT-MARK", 80)
content2 = WaitErrMarkers(errPath, "PTYERR-MARK", 2)
p2.close()
parts = content2.split("PTYERR-MARK")
assert(parts.len == 3, "stderr file must append across spawns, got " + str(parts.len - 1) + " markers")

# 3) The runtime event stream (--event-fd=2) lands in the file, not on the
#    user's screen: a governed run emits policy_effective at startup.
evChild = scratch + "/ev_child.al"
fs.writeFile(evChild, "print(\"PTYOUT-MARK\")\n")
eventErr = scratch + "/events.log"
flags = "--allow-fs=" + scratch
p3 = pty.spawn([bin, "--event-fd=2", "--permission", flags, evChild], 24, 80, {"stderrFile": eventErr})
out3 = ReadUntilMark(p3, "PTYOUT-MARK", 80)
events = WaitErrMarkers(eventErr, "policy_effective", 1)
p3.close()
assert(out3.find("PTYOUT-MARK") >= 0, "event-fd child must still run on the pty: " + out3)
assert(out3.find("policy_effective") < 0, "pty stream must not carry event bytes: " + out3)
assert(events.find("policy_effective") >= 0, "events must land in the stderr file: " + events)

# 4) An unusable path fails the spawn with a typed error, no child runs.
threwType = ""
try {
    pty.spawn(childCmd, 24, 80, {"stderrFile": scratch + "/no_such_dir/x.log"})
} catch e : FileNotFoundError {
    threwType = "FileNotFoundError"
} catch e {
    threwType = "other: " + type(e).name
}
assert(threwType == "FileNotFoundError", "a missing stderr directory must raise FileNotFoundError, got: " + threwType)

# 5) os.spawnProcess rejects the pty-only key instead of dropping it.
threwReject = false
try {
    os.spawnProcess(bin, ["--code", "print(1)"], {"stderrFile": errPath})
} catch e : TypeError {
    threwReject = true
}
assert(threwReject, "spawnProcess must reject stderrFile with a TypeError")

# 6) stderrFile composes with the other spawn options.
composedErr = scratch + "/composed.log"
composedPosix = ["/bin/sh", "-c", "echo COMPOSED-OUT; echo COMPOSED-ERR >&2"]
composedWin = ["cmd.exe", "/c", "echo COMPOSED-OUT & echo COMPOSED-ERR 1>&2"]
composedCmd = sys.platform == "windows" ? composedWin : composedPosix
composedBase = sys.platform == "windows" ? {"env": {"FOO": "bar"}, "newProcessGroup": true, "timeoutMs": 10000}
                                         : {"env": {"FOO": "bar"}, "cwd": scratch, "newProcessGroup": true,
                                            "timeoutMs": 10000}
opts = composedBase
opts["stderrFile"] = composedErr
p4 = pty.spawn(composedCmd, 24, 80, opts)
out4 = ReadUntilMark(p4, "COMPOSED-OUT", 80)
composed = WaitErrMarkers(composedErr, "COMPOSED-ERR", 1)
p4.close()
assert(out4.find("COMPOSED-OUT") >= 0, "composed spawn must run on the pty: " + out4)
assert(out4.find("COMPOSED-ERR") < 0, "composed spawn must keep stderr off the pty: " + out4)
assert(composed.find("COMPOSED-ERR") >= 0, "composed stderr must reach the file: " + composed)

fs.removeTree(scratch)
print("PASS pty spawn stderr file")
