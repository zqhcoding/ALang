#!al
# Pins the container-handle semantics of tcpListen/udpBind (reviews/issues/
# issue_61_socket_ctx_no_finalize_20260915.md): handles are GC-tracked
# container objects, listeners are registry-rooted (fire-and-forget safe),
# close is idempotent, use-after-close is a typed error, and the shutdown
# sweep releases everything still held at exit (leak gate: 0 LSan reports).
import socket

# --- 1. Handles are container objects (dict-shaped), not bare ptrs ---
srv = socket.tcpListen("127.0.0.1", 47261)
assert(srv != void, "tcpListen returns a handle")
assert(type(srv).name == "dict", "tcpListen handle is a container object, got: " + type(srv).name)
uh = socket.udpBind("127.0.0.1", 47263)
assert(uh != void, "udpBind returns a handle")
assert(type(uh).name == "dict", "udpBind handle is a container object, got: " + type(uh).name)

# --- 2. Listener fire-and-forget: dropping the handle keeps the listener ---
socket.tcpListen("127.0.0.1", 47265)
# Allocation churn: force at least one GC cycle so a finalizer-based design
# would have closed the listener; the registry-rooted design keeps it.
s = 0
for i : range(20000) {
    d = {"k": i}
    s = s + d["k"]
}
assert(s == 199990000, "churn sanity, got: " + str(s))
c = socket.tcpConnect("127.0.0.1", 47265)
assert(c != void, "fire-and-forget listener still accepts after GC churn")
socket.tcpClose(c)
<: "fire-and-forget listener OK"

# --- 3. udp round trip through container handles ---
r = socket.udpSendTo(uh, "ping", "127.0.0.1", 47263)
assert(r == 4, "udpSendTo sent 4 bytes, got: " + str(r))
pkt = socket.udpRecvFrom(uh, 2.0)
assert(type(pkt).name == "dict", "udpRecvFrom returns a dict")
assert(pkt["data"] == "ping", "udp round trip data mismatch: " + pkt["data"])
assert(pkt["host"] == "127.0.0.1", "udp peer host mismatch: " + pkt["host"])
<: "udp round trip OK"

# --- 4. close is idempotent (double close, both kinds) ---
socket.udpClose(uh)
socket.udpClose(uh)
socket.udpClose(srv)
socket.udpClose(srv)
<: "double close idempotent OK"

# --- 5. use-after-close is a typed error ---
ok1 = 0
try {
    socket.udpSendTo(uh, "x", "127.0.0.1", 47263)
} catch e {
    ok1 = 1
    assert(type(e).name == "OSError", "udpSendTo after close is OSError, got: " + type(e).name)
}
assert(ok1 == 1, "udpSendTo after close must throw")
ok2 = 0
try {
    socket.udpRecvFrom(uh, 1.0)
} catch e {
    ok2 = 1
    assert(type(e).name == "TypeError", "udpRecvFrom after close is TypeError, got: " + type(e).name)
}
assert(ok2 == 1, "udpRecvFrom after close must throw")

# --- 6. non-handle arguments are rejected ---
ok3 = 0
try {
    socket.udpClose(42)
} catch e {
    ok3 = 1
    assert(type(e).name == "TypeError", "udpClose(int) is TypeError, got: " + type(e).name)
}
assert(ok3 == 1, "udpClose(int) must throw")
ok4 = 0
try {
    socket.udpSendTo({"a": 1}, "x", "127.0.0.1", 1)
} catch e {
    ok4 = 1
    assert(type(e).name == "TypeError", "udpSendTo(non-handle) is TypeError, got: " + type(e).name)
}
assert(ok4 == 1, "udpSendTo(non-handle dict) must throw")
ok5 = 0
try {
    socket.udpRecvFrom("nope")
} catch e {
    ok5 = 1
    assert(type(e).name == "TypeError", "udpRecvFrom(str) is TypeError, got: " + type(e).name)
}
assert(ok5 == 1, "udpRecvFrom(str) must throw")

# --- 7. close releases the fd: the same port can be bound again ---
srv2 = socket.tcpListen("127.0.0.1", 47267)
socket.udpClose(srv2)
srv3 = socket.tcpListen("127.0.0.1", 47267)
assert(srv3 != void, "port reusable after listener close (fd released)")
<: "listener close releases fd OK"

# --- 8. hold both kinds to exit: shutdown sweep must free them ---
# (leak gate: Linux LSan expects 0 reports for this file)
held1 = socket.tcpListen("127.0.0.1", 47269)
held2 = socket.udpBind("127.0.0.1", 47271)
assert(held1 != void && held2 != void, "handles held to exit")
<: "PASS: container handle semantics"
