#!al
# Gate matrix for the network-facing interfaces: outbound shapes
# (tcpConnect/dnsResolve/udpSendTo/http.get) are net.connect on the judged
# host, listening shapes (tcpListen/udpBind/http.server) are net.listen, and
# http.staticFile is fs.read on the resolved served path (the module judges
# it per request). "Gate allowed" shows as OK or SYS-ERR - the probe
# endpoints are closed ports, so the syscall may refuse after the gate
# passed; only a DENIED line fails the grant case. POSIX only.
import fs
import os
import sys
import gov_util

assert(sys.platform != "windows", "the net gate matrix fixture layout is POSIX-only")

bin = gov_util.SysExec()
dir = gov_util.EntryDir()
child = dir + "/gate_sidefx_child.al"
FX = "/tmp/alang_gate_fx"

try {
  fs.removeTree(FX)
} catch e {
  # absent fixtures: nothing to clean
}
fs.mkDir(FX, true, false)
fs.writeFile(FX + "/w.txt", "x")

function Run(flags, op) {
  return os.popen(%"{bin} {flags} {child} {op} 2>&1")
}

function AssertAllowed(r, op) {
  assert(r.find("DENIED") < 0, %"{op} with the grant must not be denied, got: {r}")
  assert(r.find("OK") >= 0 || r.find("SYS-ERR") >= 0, %"{op} must proceed past the gate, got: {r}")
}

# 1) Outbound connect family.
for op : ["socket.tcpConnect", "socket.dnsResolve", "http.get"] {
  r = Run("--permission", op)
  assert(r.find("DENIED net.connect") >= 0, %"{op} without a grant must deny net.connect, got: {r}")
  r = Run("--permission --allow-net=127.0.0.1", op)
  AssertAllowed(r, op)
}

# 2) udpSendTo needs a listening-side grant for its local bind first, then
#    the destination host grant decides the send.
r = Run("--permission --allow-net-listen=127.0.0.1", "socket.udpSendTo")
assert(r.find("DENIED net.connect") >= 0, %"udpSendTo with only the bind granted must deny the send, got: {r}")
r = Run("--permission --allow-net-listen=127.0.0.1 --allow-net=127.0.0.1", "socket.udpSendTo")
AssertAllowed(r, "socket.udpSendTo")

# 3) Listening family.
for op : ["socket.tcpListen", "socket.udpBind", "http.server"] {
  r = Run("--permission", op)
  assert(r.find("DENIED net.listen") >= 0, %"{op} without a grant must deny net.listen, got: {r}")
  r = Run("--permission --allow-net-listen=127.0.0.1", op)
  AssertAllowed(r, op)
}

# 4) http.staticFile is fs.read on the resolved served path, not net.
r = Run("--permission", "http.staticFile")
assert(r.find("DENIED fs.read") >= 0, %"staticFile without an fs grant must deny fs.read, got: {r}")
assert(r.find("DENIED net.connect") < 0, %"staticFile must not be judged as net, got: {r}")
r = Run("--permission --allow-fs-read=" + FX, "http.staticFile")
AssertAllowed(r, "http.staticFile")

# 5) Deny rules win over broad allows for the judged host.
r = Run("--permission --allow-net --deny-net=127.0.0.1", "socket.tcpConnect")
assert(r.find("DENIED net.connect") >= 0, %"deny-net must win over allow-net, got: {r}")

fs.removeTree(FX)

<: "PASS: net gate matrix"
