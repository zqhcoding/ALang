#!al
# Guard (macOS Seatbelt / Linux Landlock): under a net "none" sandbox policy
# Unix-domain IPC keeps working. A sandboxed run connects OUT to a unix
# socket served by an unsandboxed control server, and a sandboxed al verify
# hosts its control channel on a unix socket inside the policy's writable
# subtree and answers a connection from the host side.
import fs
import os
import path
import socket
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])

if sys.platform == "windows" {
    print("SKIP safety sandbox unix on Windows")
    sys.exit(0)
}

scratch = os.mkTmpDir()
real = fs.realpath(scratch).replace("\\", "/")
rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin)))).replace("\\", "/")

function PolicyPath(name) {
    policyPath = scratch + "/" + name
    if sys.platform == "darwin" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real + "\"]},\"net\":\"none\"}")
    } else {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal +
                                 "\",\"/usr\",\"/etc\",\"/proc\",\"/dev\",\"/sys\"],\"write\":[\"" + real +
                                 "\"]},\"net\":\"none\"}")
    }
    return policyPath

}

# A host whose kernel does not enable the Landlock LSM fail-closes every
# policy, so the runtime assertions cannot run there.
landlockEnabled = true
if sys.platform == "linux" {
    probe = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("probe.json") + "\" --code \"print(1)\" 2>&1")
    landlockEnabled = probe.find("Landlock is unavailable") < 0
}

if !landlockEnabled {
    fs.removeTree(scratch)
    print("SKIP safety sandbox unix: this kernel does not enable the Landlock LSM")
    sys.exit(0)
}

sleeper = scratch + "/ctl_sleeper.al"
fs.writeFile(sleeper, "import time\ntime.sleep(600)\n")

# 1) A sandboxed run connects out to a unix control server: the net none
#    policy keeps the Unix family usable.
serverSock = real + "/ctl_out.sock"
srv = os.spawn([bin, "verify", "--control=unix:" + serverSock, sleeper])
ready = false
for i : range(100) {
    if fs.exists(serverSock) {
        ready = true
        break
    }
    time.sleep(0.05)
}
assert(ready, "the unsandboxed control server did not create its unix socket")

clientChild = dir + "/sandbox_unix_client.al"
out = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json") + "\" \"" + clientChild + "\" \"" +
               serverSock + "\" 2>&1")
assert(out.find("UNIX-SANDBOX-OK") >= 0, "a sandboxed run must connect out over a unix socket: " + out)

# 2) A sandboxed al verify hosts its control channel: the bind happens
#    inside the container and the host side completes the round trip.
#    Options must follow the verify subcommand: the subcommand rewrite only
#    fires when verify is the first token.
serverSock2 = real + "/ctl_in.sock"
srv2 = os.spawn([bin, "verify", "--sandbox-os=" + PolicyPath("none2.json"), "--control=unix:" + serverSock2, sleeper])
ready2 = false
for i : range(100) {
    if fs.exists(serverSock2) {
        ready2 = true
        break
    }
    time.sleep(0.05)
}
assert(ready2, "the sandboxed control server did not create its unix socket (fail-closed exit?)")

conn = socket.unixConnect(serverSock2, timeout=10)
socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
reply = socket.tcpRecv(conn, 10)
socket.tcpClose(conn)
assert(reply.find("\"ok\":true") >= 0, "the sandboxed control server must answer hello: " + reply)

fs.removeTree(scratch)
print("PASS safety sandbox unix")
