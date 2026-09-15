#!al
# Leak-audit guard: hold a bound UDP handle until process exit without
# closing it. udpBind returns a container object whose __finalize
# (SocketUdpFinalize) unwatch/closes the fd and frees the SocketContext at VM
# shutdown, so this must exit with 0 LeakSanitizer reports (issue_61 fix).
# See tests/socket/test_hold_listener_exit.al for the audit contract.
import socket

u = socket.udpBind("127.0.0.1", 47233)
assert(u != void, "udp handle created")
<: "GUARD-OK: udp handle held to exit"
