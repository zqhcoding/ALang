#!al
# Child fixture: fault injection on the network operations. The injected
# failure surfaces as the plain system error class carrying the configured
# errno; the next call behaves normally.
import socket
import http

try {
    socket.tcpConnect("127.0.0.1", 1)
    assert(false, "the injected socket fault must raise")
} catch e : OSError {
    assert(type(e).name == "OSError", "injected socket fault class: " + type(e).name)
    assert(e.errno == 111, "injected socket errno: " + str(e.errno))
}
try {
    socket.tcpConnect("127.0.0.1", 1)
    assert(false, "the refused connection must raise")
} catch e : ConnectionRefusedError {
}

try {
    http.get("http://127.0.0.1:1/")
    assert(false, "the injected http fault must raise")
} catch e : OSError {
    assert(type(e).name == "OSError", "injected http fault class: " + type(e).name)
    assert(e.errno == 111, "injected http errno: " + str(e.errno))
}
try {
    http.get("http://127.0.0.1:1/")
    assert(false, "the refused request must raise")
} catch e : ConnectionRefusedError {
}
print("NET-FAULT-OK")
