#!al
# Guard: an ungated run keeps the documented os.kill contract, including a
# real signal to the interpreter itself. Under an enforcing capability
# policy a real signal and every process-group form reach only the managed
# children of the run; the interpreter, broadcast targets and unmanaged
# processes are refused with CapabilityError and the refusal is recorded as
# a capability denial, not as a spawn denial.
import os
import sys
import path

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

if sys.platform == "windows" {
    print("SKIP os kill contract on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/kill_governed_child.al"

    ungated = os.popen("\"" + bin + "\" \"" + child + "\" ungated 2>&1")
    assert(ungated.find("SELF-SIGNAL-OK") >= 0, "ungated self signal must work: " + ungated)
    assert(ungated.find("NEGATIVE-FORMS-OK") >= 0, "ungated pid <= 0 forms must raise ValueError: " + ungated)

    managed = os.popen("\"" + bin + "\" --permission --allow-run=sleep --event-fd=1 \"" + child + "\" managed 2>&1")
    assert(managed.find("KILL-GOVERNED-OK") >= 0, "managed children must be signalable: " + managed)
    assert(managed.find("REFUSED-OK") >= 0, "refused targets were not all refused: " + managed)
    assert(managed.find("\"type\":\"capability_denied\"") >= 0, "kill refusal must emit capability_denied: " + managed)
    assert(managed.find("\"type\":\"process_spawn_denied\"") < 0, "a kill refusal is not a spawn denial: " + managed)

    probe = os.popen("\"" + bin + "\" --permission --allow-run \"" + child + "\" probe 2>&1")
    assert(probe.find("PROBE-OK") >= 0, "signal-0 self probe must stay available: " + probe)
    assert(probe.find("REFUSED-OK") >= 0, "refused targets were not all refused: " + probe)
    print("PASS os kill contract")
}
