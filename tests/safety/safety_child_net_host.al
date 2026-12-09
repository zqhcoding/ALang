#!al
# Probe fixture for host-smuggling gate checks: performs one socket operation
# on the host string given by argv and reports the outcome. The gate decides
# before the syscall, so a refused connection on the probe port still proves
# the gate allowed the operation (GATE-OK).
# usage: al safety_child_net_host.al <connect|listen> <host> <port>
import socket
import sys

# The console does not treat single quotes as arg quotes on Windows: a
# POSIX-style quoted host arrives with its quotes attached. Strip them so
# the gate judges the intended host string on every platform.
host = sys.argv[2]
if host.startsWith("'") && host.endsWith("'") && host.len >= 2 {
  host = host.slice(1, host.len - 1)
}
op = sys.argv[1]
port = int(sys.argv[3])
try {
  if op == "connect" {
    socket.tcpConnect(host, port, 200)
  } else {
    socket.tcpListen(host, port)
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
} catch e : DnsError {
  print("DNS-ERR")
} catch e {
  # The gate allowed the operation; the socket layer refused it
  # (nothing listens on the probe port / port busy for a listen).
  print("GATE-OK")
}
