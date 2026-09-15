#!al
# Leak-audit guard: hold a bound UDP handle until process exit without
# closing it. udpBind returns a bare PTR SocketContext with no __finalize
# (same pattern as tcpListen), so the VM shutdown sweep cannot release it.
# See tests/socket/test_hold_listener_exit.al for the audit contract.
import socket

u = socket.udpBind("127.0.0.1", 47233)
assert(u != void, "udp handle created")
<: "GUARD-OK: udp handle held to exit"
