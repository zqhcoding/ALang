#!al
# Leak-audit guard: hold a listening TCP socket until process exit without
# closing it. tcpListen returns a registry-rooted container object; the
# module-namespace __finalize sweep tears down the fd and SocketContext at VM
# shutdown, so this must exit with 0 LeakSanitizer reports (issue_61 fix).
# Under the leak gate this test IS the assertion.
import socket

s = socket.tcpListen("127.0.0.1", 47231)
assert(s != void, "listener created")
<: "GUARD-OK: listener held to exit"
