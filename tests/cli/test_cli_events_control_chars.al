#!al
# Guard: structured events stay valid JSON when an embedded string carries a
# control character (tab, carriage return, U+0001). A JSON string may not
# hold a raw control character, and a raw carriage return splits the event
# line, so every event line has to parse and the embedded values (a denied
# resource, a shell command in argv, a revoked resource) have to round-trip
# intact.
import json
import os
import sys
import path

function EntryDir() { return path.dirName(sys.argv[0]) }

bin = sys.executable
child = EntryDir() + "/events_control_chars_child.al"
base = os.tmpDir()
stderrDiscard = sys.platform == "windows" ? " 2>NUL" : " 2>/dev/null"
cmd = "\"" + bin + "\" --permission --allow-run --event-fd=1 \"" + child + "\" \"" + base + "\"" + stderrDiscard
out = os.popen(cmd)

want = [base + "/tab\there.txt", base + "/cr\rhere.txt", base + "/ctl" + chr(1) + "here.txt", "revoke\tname",
        "revoke\rname", "revoke" + chr(1) + "name"]
saw = [0, 0, 0, 0, 0, 0]
denied = 0
narrowed = 0
spawned = 0
exited = 0
lines = out.split("\n")
for line : lines {
    if line.find("\"type\":") < 0 {
        continue
    }
    ev = json.parse(line)
    if ev.type == "process_spawn" {
        assert(len(ev.details.argv) == 3, "shell argv shape: " + str(ev.details.argv))
        assert(ev.details.argv[2] == "echo a\there", "shell command did not round-trip: " + str(ev.details.argv[2]))
        spawned = spawned + 1
        continue
    }
    if ev.type == "process_exit" {
        exited = exited + 1
        continue
    }
    if ev.type == "capability_denied" {
        denied = denied + 1
    } elif ev.type == "policy_narrowed" {
        narrowed = narrowed + 1
    } elif ev.type != "policy_effective" && ev.type != "native_call_resident" {
        assert(false, "unexpected event type: " + ev.type)
    }
    if ev.type != "capability_denied" && ev.type != "policy_narrowed" {
        continue
    }
    hit = -1
    for i : range(len(want)) {
        if ev.resource == want[i] {
            hit = i
        }
    }
    assert(hit >= 0, "event resource did not round-trip: " + ev.type + " " + str(ev.resource))
    saw[hit] = saw[hit] + 1
}
assert(denied == 3, "capability_denied seen " + str(denied) + " times")
assert(narrowed == 3, "policy_narrowed seen " + str(narrowed) + " times")
assert(spawned == 1 && exited == 1, "process events: spawn " + str(spawned) + " exit " + str(exited))
for i : range(len(want)) {
    assert(saw[i] == 1, "resource seen " + str(saw[i]) + " times: " + str(want[i]))
}
print("PASS cli events control chars")
