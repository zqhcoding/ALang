#!al
# Guard: a run under an enforcing capability policy hands its policy to the
# ALang interpreters it starts. The nested run cannot read, write or spend
# beyond the parent's grants, whether a shell command or a clean-environment
# spawn starts it; its own command line may only narrow the inherited
# policy; the channel itself is read-only; and an ordinary run without a
# policy leaves its children unrestricted.
import fs
import os
import json
import path
import sys

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

if sys.platform == "windows" {
    print("SKIP safety policy inherit on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    parent = dir + "/policy_inherit_parent.al"
    child = dir + "/policy_inherit_child.al"
    scratch = fs.realpath(os.mkTmpDir())
    outFile = scratch + "/quota.txt"
    base = "--permission --allow-fs-read=" + scratch + " --allow-fs-write=" + scratch +
           " --allow-run=/bin/sh --allow-run=" + bin + " --allow-env-write=AL_INHERITED_OPTIONS" +
           " --max-fs-bytes=10"

    function RunParent(flags, probe, extra) {
        return os.popen("\"" + bin + "\" " + flags + " \"" + parent + "\" \"" + child + "\" " + probe + " \"" +
                        outFile + "\" " + extra + " 2>&1")
    }

    # Inherited as-is: the parent's grants, quota and read-only channel hold.
    inherited = RunParent(base, "/etc/hosts", "-")
    assert(inherited.find("Picked up AL_INHERITED_OPTIONS=") >= 0, "nested run must report the channel: " + inherited)
    assert(inherited.find("DENIED") >= 0, "nested run read beyond the parent's grants: " + inherited)
    assert(inherited.find("SETENV-REFUSED") >= 0, "nested run rewrote the policy channel: " + inherited)
    assert(inherited.find("BUDGET") >= 0, "nested run must inherit the parent's write quota: " + inherited)
    assert(inherited.find("CLEANENV-EXIT:0") >= 0, "clean-environment spawn lost the policy: " + inherited)

    # A grant on the nested command line is ignored and reported.
    widened = RunParent(base, "/etc/hosts", "--allow-fs-read=/")
    assert(widened.find("ignoring '--allow-fs-read=/'") >= 0, "widening option must be reported: " + widened)
    assert(widened.find("DENIED") >= 0, "nested command line widened the policy: " + widened)
    assert(widened.find("CLEANENV-EXIT:0") >= 0, "clean-environment spawn widened the policy: " + widened)

    # A denial on the nested command line narrows the inherited policy.
    narrowed = RunParent(base + " --allow-fs-read=/etc/hosts", "/etc/hosts", "--deny-fs=/etc/hosts")
    assert(narrowed.find("DENIED") >= 0, "nested denial must narrow the inherited policy: " + narrowed)
    assert(narrowed.find("ignoring") < 0, "a narrowing option is not reported as ignored: " + narrowed)
    assert(narrowed.find("CLEANENV-EXIT:0") >= 0, "clean-environment spawn must honor the nested denial: " + narrowed)

    # The inherited grant itself reaches the nested run.
    granted = RunParent(base + " --allow-fs-read=/etc/hosts", "/etc/hosts", "-")
    assert(granted.find("READ-OK") >= 0, "parent grant must reach the nested run: " + granted)
    assert(granted.find("CLEANENV-EXIT:3") >= 0, "clean-environment spawn must see the parent grant: " + granted)

    # The nested run reports the inherited baseline as its locked policy source.
    events = os.popen("AL_INHERITED_OPTIONS=\"--permission\" \"" + bin +
                      "\" --event-fd=1 --code \"print(1)\" 2>/dev/null")
    sourced = false
    for line : events.split("\n") {
        if line.find("\"type\":\"policy_effective\"") >= 0 {
            ev = json.parse(line)
            assert(ev.details.lockState.locked == true, "inherited policy must be locked")
            assert(ev.details.lockState.source == "inherited", "policy source must be inherited: " + line)
            sourced = true
        }
    }
    assert(sourced, "policy_effective event missing: " + events)

    # An ordinary run hands no policy to its children.
    free = RunParent("", "/etc/hosts", "-")
    assert(free.find("READ-OK") >= 0, "an ordinary run must not restrict its children: " + free)
    assert(free.find("SETENV-OK") >= 0, "an ordinary run must not guard the channel: " + free)
    assert(free.find("WRITE-OK") >= 0, "an ordinary run must not impose a quota: " + free)
    assert(free.find("Picked up AL_INHERITED_OPTIONS") < 0, "an ordinary run must not publish the channel: " + free)

    fs.removeTree(scratch)
    print("PASS safety policy inherit")
}
