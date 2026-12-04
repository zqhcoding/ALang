#!al
# Child fixture: one udpSendTo to the host:port given as argv, so a gated
# parent run can observe the net.connect decision on the DESTINATION host.
# The bind host stays 0.0.0.0 so a destination deny rule on the probe host
# cannot collide with the bind step of the fixture itself.
# The gate decides before the syscall: a socket-layer refusal (nothing
# listening on the probe port) still proves the gate allowed the operation.
import socket
import sys

try {
  u = socket.udpBind("0.0.0.0", 0)
  socket.udpSendTo(u, "gate-probe", sys.argv[1], int(sys.argv[2]))
  socket.udpClose(u)
  print("SENT")
} catch e : CapabilityError {
  print("DENIED " + e.capability + " " + e.resource)
} catch e {
  print("SYS-ERR " + type(e).name)
}
