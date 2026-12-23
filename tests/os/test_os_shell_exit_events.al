#!al
# Guard: the shell command family records process_spawn and process_exit
# events for popen and popenBytes, and the exit event carries the command's
# real exit code (a signal death reports 128 + the signal number).
import os
import sys
import path
import json

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

function ExitCodes(text, source) {
    codes = []
    for line : text.split("\n") {
        if line.find("\"type\":\"process_exit\"") >= 0 && line.find("\"source\":\"" + source + "\"") >= 0 {
            ev = json.parse(line)
            codes.append(ev.details.exitCode)
        }
    }
    return codes
}

if sys.platform == "windows" {
    print("SKIP os shell exit events on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/shell_exit_events_child.al"
    out = os.popen("\"" + bin + "\" --event-fd=1 \"" + child + "\" 2>&1")
    assert(out.find("DONE") >= 0, "shell events child failed: " + out)
    assert(out.find("\"type\":\"process_spawn\"") >= 0, "process_spawn missing: " + out)
    assert(out.find("\"source\":\"popenBytes\"") >= 0, "popenBytes must record its process events: " + out)

    popenCodes = ExitCodes(out, "popen")
    assert(popenCodes.len == 2, "popen must record one exit per command, got: " + str(popenCodes.len))
    seenExit = false
    seenSignal = false
    for code : popenCodes {
        if code == 3 {
            seenExit = true
        }
        if code == 143 {
            seenSignal = true
        }
    }
    assert(seenExit, "popen exit code must be the command's status 3, got: " + popenCodes.toString())
    assert(seenSignal, "a signal death must report 128 + 15, got: " + popenCodes.toString())

    bytesCodes = ExitCodes(out, "popenBytes")
    assert(bytesCodes.len == 1 && bytesCodes[0] == 5, "popenBytes exit code must be 5, got: " + bytesCodes.toString())
    print("PASS os shell exit events")
}
