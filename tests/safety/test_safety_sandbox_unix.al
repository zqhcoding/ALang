#!al
# Guard (macOS Seatbelt / Linux Landlock / Windows AppContainer): under a net
# "none" sandbox policy Unix-domain IPC keeps working. A sandboxed run connects
# OUT to a unix socket served by an unsandboxed control server, and a sandboxed
# al verify hosts its control channel on a unix socket inside the policy's
# writable subtree and answers a connection from the host side. Each channel
# client ends its run by advancing the virtual clock past the sleeper: a
# parked verify run exits only when its script finishes, which releases the
# endpoint file (held open by the server on Windows) before the cleanup.
import fs
import os
import path
import socket
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])

scratch = os.mkTmpDir()
real = fs.realpath(scratch).replace("\\", "/")
rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin)))).replace("\\", "/")

function PolicyPath(name) {
    policyPath = scratch + "/" + name
    if sys.platform == "darwin" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real + "\"]},\"net\":\"none\"}")
    } else if sys.platform == "windows" {
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + real + "\",\"" + rootReal +
                                 "\"],\"write\":[\"" + real + "\"]},\"net\":\"none\"}")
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
#    policy keeps the Unix family usable. The fixture retries the connect
#    while the server starts: fs.exists cannot see the Windows AF_UNIX
#    endpoint file, so readiness is probed by connecting.
serverSock = real + "/ctl_out.sock"
srv = os.spawn([bin, "verify", "--control=unix:" + serverSock, sleeper])

clientChild = dir + "/sandbox_unix_client.al"
out = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json") + "\" \"" + clientChild + "\" \"" +
               serverSock + "\" 2>&1")
assert(out.find("UNIX-SANDBOX-OK") >= 0, "a sandboxed run must connect out over a unix socket: " + out)
# The fixture ends the run by advancing the virtual clock past the
# sleeper's virtual sleep: a parked verify run ends only when its script
# finishes, which releases the endpoint file before the scratch cleanup.
srv.wait()

# 2) A sandboxed al verify hosts its control channel: the bind happens
#    inside the container and the host side completes the round trip.
#    Options must follow the verify subcommand: the subcommand rewrite only
#    fires when verify is the first token. The host side probes readiness by
#    connecting for the same reason as above.
serverSock2 = real + "/ctl_in.sock"
srv2 = os.spawn([bin, "verify", "--sandbox-os=" + PolicyPath("none2.json"), "--control=unix:" + serverSock2, sleeper])

conn = void
for i : range(100) {
    try {
        conn = socket.unixConnect(serverSock2, timeout=2)
        break
    } catch e {
        time.sleep(0.1)
    }
}
assert(conn != void, "the sandboxed control server never accepted a connection")
socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
reply = socket.tcpRecv(conn, 10)
assert(reply.find("\"ok\":true") >= 0, "the sandboxed control server must answer hello: " + reply)
# End the run by advancing the virtual clock past the sleeper's virtual
# sleep: a parked verify run ends only when its script finishes, and the
# endpoint file (a file the server holds open on Windows) must be released
# before the scratch cleanup.
socket.tcpSend(conn, "{\"id\":2,\"cmd\":\"advanceTime\",\"ms\":700000}\n")
advanceReply = socket.tcpRecv(conn, 10)
assert(advanceReply.find("\"ok\":true") >= 0, "advanceTime must be acknowledged: " + advanceReply)
socket.tcpClose(conn)
srv2.wait()

fs.removeTree(scratch)
print("PASS safety sandbox unix")
