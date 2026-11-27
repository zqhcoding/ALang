#!al
# Socket UDP edges beyond the round-trip guard: binding the same host:port
# twice conflicts with OSError, an empty datagram send reports 0 bytes, and
# a send to a closed loopback port follows fire-and-forget semantics (the
# send itself is accepted; any ICMP-derived error surfaces on a LATER
# operation, so both an int result and an OSError are accepted here and the
# observed shape is printed as diagnostic).
import socket

PORT_A = 47971
PORT_B = 47972

# 1) Same host:port binds conflict.
a = socket.udpBind("127.0.0.1", PORT_A)
threw = false
try {
  socket.udpBind("127.0.0.1", PORT_A)
} catch e : OSError {
  threw = true
}
assert(threw, "a second bind on the same host:port must throw OSError")
socket.udpClose(a)

# 2) A distinct port binds fine (the conflict is the pair, not the call).
b = socket.udpBind("127.0.0.1", PORT_B)
assert(b != void, "a free port must bind")

# 3) An empty datagram send reports 0 bytes without error.
n = socket.udpSendTo(b, "", "127.0.0.1", PORT_B)
assert(n == 0, %"an empty datagram send must report 0 bytes, got: {n}")

# 4) A datagram to a closed loopback port: the send call itself is
#    accepted (fire-and-forget) on this platform; record the shape.
shape = "accepted"
try {
  n2 = socket.udpSendTo(b, "x", "127.0.0.1", 1)
  if n2 < 0 {
    shape = "negative"
  }
} catch e {
  shape = "threw " + type(e).name
}
print("unreachable-send shape: " + shape)

socket.udpClose(b)
socket.udpClose(b)

<: "PASS: socket udp edges"
