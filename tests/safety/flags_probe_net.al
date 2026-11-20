#!al
# Probe fixture for the net capability flags: one socket operation selected
# by argv. The gate decides BEFORE the syscall, so a refused connection on
# the probe port still proves the gate allowed the operation (GATE-OK).
# usage: al flags_probe_net.al <connect|listen>
import socket
import sys

mode = sys.argv[1]
try {
  if mode == "connect" {
    socket.tcpConnect("127.0.0.1", 1, 200)
  } else {
    socket.tcpListen("127.0.0.1", 47991)
  }
  print("OK")
} catch e : CapabilityError {
  print("DENIED " + e.capability)
} catch e {
  # The gate allowed the operation; the socket layer refused it
  # (nothing listens on port 1 / the probe port is busy).
  print("GATE-OK")
}
