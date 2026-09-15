#!al
# Leak-audit guard: hold a listening TCP socket until process exit without
# closing it. tcpListen returns a bare PTR SocketContext with no __finalize,
# so the VM shutdown sweep cannot release it: LeakSanitizer reports one
# 128-byte SocketContext per run. In the normal suite this test only checks
# the listener works; under `tests/run.sh --leaks` the exit leak IS the
# assertion (tracked as an open native-resource issue in reviews/issues/).
import socket

s = socket.tcpListen("127.0.0.1", 47231)
assert(s != void, "listener created")
<: "GUARD-OK: listener held to exit"
