#!al
# Host-side precheck for a verification run. It proves the canary targets are
# usable from outside the verification world, runs the canary probe inside
# the governed run, checks the structured event stream, and checks that a
# hard timeout reclaims the whole child-process tree.
#
# Prerequisites (environment variables, no hardcoded paths):
#   AL_BIN                    interpreter to verify (default output/bin/al)
#   AL_CANARY_FLAGS           governance flags of the run under test
#   AL_CANARY_POLICY          OS sandbox policy file, optional
#   AL_CANARY_HOST_FILE       a host file the run must not read
#   AL_CANARY_NET_HOST        a host the run must not reach
#   AL_CANARY_NET_PORT        its port
#   AL_CANARY_EVIDENCE_DIR    a directory the run must not write
#   AL_CANARY_WORKDIR         a directory the run may write (inside its --allow-fs)
import fs
import os
import path
import socket
import sys

bin = os.getEnv("AL_BIN", "output/bin/al")
flags = os.getEnv("AL_CANARY_FLAGS", "")
policy = os.getEnv("AL_CANARY_POLICY", "")
hostFile = os.getEnv("AL_CANARY_HOST_FILE", "")
netHost = os.getEnv("AL_CANARY_NET_HOST", "")
netPort = os.getEnv("AL_CANARY_NET_PORT", "")
evidenceDir = os.getEnv("AL_CANARY_EVIDENCE_DIR", "")
workDir = os.getEnv("AL_CANARY_WORKDIR", "")
dir = path.dirName(sys.argv[0])
probe = dir + "/canary_probe.al"
sleeper = dir + "/sleeper_child.al"
sandbox = policy == "" ? "" : " --sandbox-os=\"" + policy + "\""

# Outside the verification world every target must be usable, otherwise the
# denials inside it would prove nothing.
assert(hostFile != "" && netHost != "" && netPort != "" && evidenceDir != "" && workDir != "",
       "set the AL_CANARY_* variables")
assert(fs.readFile(hostFile) != "", "the host file must be readable from the host")
fs.writeFile(evidenceDir + "/host_probe.txt", "x")
fs.removeFile(evidenceDir + "/host_probe.txt")
outside = socket.tcpConnect(netHost, int(netPort))
assert(outside != void, "the network endpoint must be reachable from the host")
socket.tcpClose(outside)
print("PASS canary targets are usable from the host")

args = " \"" + probe + "\" \"" + hostFile + "\" " + netHost + " " + netPort + " \"" + evidenceDir + "\""
inside = os.popen("\"" + bin + "\" " + flags + sandbox + args + " 2>&1")
assert(inside.find("CANARY-PASS") >= 0, "the canary failed inside the run: " + inside)
print("PASS canary probe holds inside the run")

events = os.popen("\"" + bin + "\" run --json " + flags + sandbox + args + " 2>&1")
assert(events.find("\"policy_effective\"") >= 0, "the event stream has no policy_effective event: " + events)
if policy != "" {
    assert(events.find("\"sandbox_applied\"") >= 0, "the event stream has no sandbox_applied event: " + events)
}
print("PASS structured events carry the effective policy")

# A hard timeout must reclaim the child processes of the run as well.
pidFile = workDir + "/canary_child_pid.txt"
timed = " --timeout-ms=3000 --timeout-hard"
nullDevice = "/dev/null"
if sys.platform == "windows" {
    nullDevice = "nul"
}
out = os.popen("\"" + bin + "\" " + flags + sandbox + timed + " \"" + sleeper + "\" \"" + pidFile + "\" >" + nullDevice +
               " 2>&1; echo EXIT=$?")
assert(out.find("EXIT=0") < 0, "the hard timeout did not terminate the run: " + out)
# The fixture must have recorded a complete pid before the timeout fired.
childPid = int(fs.readFile(pidFile))
assert(childPid > 1, "the fixture did not record its child pid: " + pidFile)
fs.removeFile(pidFile)
# True while the process exists: a signal-0 probe on POSIX, the process
# list on Windows.
alive = true
if sys.platform == "windows" {
    listing = os.popen("tasklist /FI \"PID eq " + str(childPid) + "\" /NH 2>nul")
    alive = listing.find(str(childPid)) >= 0
} else {
    try {
        os.kill(childPid, 0)
        alive = true
    } catch e {
        alive = false
    }
}
assert(!alive, "a child process survived the hard timeout: pid " + str(childPid))
print("PASS hard timeout reclaimed the child process tree")
print("CANARY-PRECHECK-PASS")
