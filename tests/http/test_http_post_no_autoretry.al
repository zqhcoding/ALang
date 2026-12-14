import http
import socket
import time

# The client must never resend a failed request on its own: the transport's
# stock behavior presets one silent retry after a send/recv failure, which
# would submit a non-idempotent POST twice (the server may already have
# acted on the first attempt). Retrying is the caller's decision.
#
# The probe forces the failure deterministically: a manual listener accepts
# the connection and closes it without reading the request - closing a
# socket with unread inbound data sends RST, which the client transport sees
# as a connection failure (not a clean EOF). With the silent retry enabled
# the client would reconnect and the server would count two connections.

const PORT = 19152
accepted = 0

srv = socket.tcpListen("127.0.0.1", PORT, manual=true)

function RstCounter() {
    extern accepted
    c = void
    while true {
        try {
            c = socket.tcpAccept(srv, 5)
        } catch e {
            break
        }
        accepted = accepted + 1
        # No read, no response: the close fires RST at the client's request.
        socket.tcpClose(c)
    }
}
counter = co RstCounter()
time.sleep(0.2)

function PostOnce() {
    try {
        return "resp:" + http.post(%"http://127.0.0.1:{PORT}/x", "payload", timeout=3, connectTimeout=3).status
    } catch e {
        return "err:" + type(e).name
    }
}
outcome = PostOnce()
# Give any illicit second connection a wide window to show up.
time.sleep(0.5)
socket.udpClose(srv)
counter.wait(3000)

assert(accepted == 1, %"client must use exactly one connection (no silent resend), saw: {accepted}")
assert(outcome.startsWith("err:") || outcome == "resp:0" || outcome.startsWith("resp:5"),
       %"the RST'd request must not report a clean success, got: {outcome}")

print("test_http_post_no_autoretry passed")
