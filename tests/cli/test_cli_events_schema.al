#!al
# Guard: structured events carry the versioned top-level schema fields across
# capability denial, resource budget, forced exit, protected signal and process
# lifecycle paths.
import os
import sys
import path
import fs
import json

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
child = dir + "/events_schema_child.al"
outFile = scratch + "/probe.txt"
stderrDiscard = sys.platform == "windows" ? " 2>NUL" : " 2>/dev/null"

function Run(step, extra) {
    return os.popen("\"" + bin + "\" " + extra + " --event-fd=1 \"" + child + "\" " + step + " \"" +
                    outFile + "\"" + stderrDiscard)
}
function HasEvent(text, typeName) {
    for line : text.split("\n") {
        if line.find("\"type\":\"" + typeName + "\"") >= 0 {
            ev = json.parse(line)
            assert(ev.schemaVersion == 1, "schemaVersion missing: " + line)
            assert(ev.phase != void, "phase missing: " + line)
            assert(ev.sessionId != void, "sessionId missing: " + line)
            assert(ev.errorCode != void && ev.errorCode != "", "errorCode missing: " + line)
            assert(ev.pid > 0, "pid missing: " + line)
            return true
        }
    }
    return false
}

deny = Run("deny", "--permission")
assert(HasEvent(deny, "policy_effective"), "policy_effective missing: " + deny)
assert(HasEvent(deny, "capability_denied"), "capability_denied missing: " + deny)
assert(deny.find("\"capability\":\"fs.read\"") >= 0, "capability field missing: " + deny)
assert(deny.find("\"file\":") >= 0 && deny.find("\"line\":") >= 0, "source location missing: " + deny)

# The file field must round-trip the real script path: on Windows the
# backslash separators have to survive the JSON escaping uncorrupted.
realChild = fs.realpath(child)
for line : deny.split("\n") {
    if line.find("\"type\":\"native_call_resident\"") >= 0 || line.find("\"type\":\"capability_denied\"") >= 0 {
        ev = json.parse(line)
        assert(ev.file == realChild, "event file field corrupted: " + ev.file)
    }
}

budget = Run("fsbudget", "--max-fs-bytes=2")
assert(HasEvent(budget, "budget_exceeded"), "budget_exceeded missing: " + budget)
assert(budget.find("\"kind\":\"fs\"") >= 0, "budget kind missing: " + budget)

forced = Run("exit", "--permission --allow-gc-collect")
assert(HasEvent(forced, "exit_forced"), "exit_forced missing: " + forced)

# SIGINT is a protected name on every platform: even with the signal
# capability granted the module refuses it and emits signal_protected (the
# boundary gate alone would deny with the function name before the per-name
# check runs).
sig = Run("signal", "--permission --allow-signal")
assert(HasEvent(sig, "signal_protected"), "signal_protected missing: " + sig)

proc = Run("process", "")
assert(HasEvent(proc, "process_spawn"), "process_spawn missing: " + proc)
assert(HasEvent(proc, "process_exit"), "process_exit missing: " + proc)

denied = Run("denied", "--permission")
assert(HasEvent(denied, "process_spawn_denied"), "process_spawn_denied missing: " + denied)
print("PASS cli events schema")
