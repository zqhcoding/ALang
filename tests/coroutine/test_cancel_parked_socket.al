#!al
# Cancel a coroutine parked in a native socket recv, then have it make
# another native park as the FIRST call in its catch, and keep using the
# connection afterwards.
#
# The cancel injection used to leave the recv park's CoroBlockWithCleanup
# entry attached with coroResumingNative set: the coroutine's next native
# call received the wrapped entry pointer as its resumeContext (type
# confusion - SocketTcpRecv's resume branch reads fields far past the 16-byte
# entry), and the recv's park reference plus its fd watcher / timeout timer
# stayed live on the abandoned context.
#
# Expected: cancel true; the post-cancel park is real (wall-clock observed);
# the connection stays usable; no crash / ASan report.

import socket
import time

host = "127.0.0.1"
port = 18475

listener = socket.tcpListen(host, port)
assert(listener != void, "tcpListen failed")

conn = socket.tcpConnect(host, port, 2.0)
assert(conn != void, "tcpConnect failed")

afterCancel = {"parked": 0}

function SlowRecv(c) {
    extern afterCancel
    try {
        socket.tcpRecv(c, 5)
    } catch e {
        # FIRST call in the catch: a parking native.
        time.sleep(0.15)
        afterCancel["parked"] = 1
    }
}

r = co SlowRecv(conn)
time.sleep(0.05)
assert(r.cancel() == true, "cancel on recv-parked coroutine")
tCancel = time.monotonic()
try {
    r.wait(5000)
} catch e {
    # observed CancelledError from the coroutine itself
}
took = time.monotonic() - tCancel
assert(afterCancel["parked"] == 1, "post-cancel native park did not run")
assert(took >= 0.10, "post-cancel park was skipped (resume-context confusion): " + str(took))

# The connection must still be usable: the abandoned recv released its park
# reference and removed its wake sources; a fresh recv re-arms them.
socket.tcpSend(conn, "after")
d = socket.tcpRecv(conn, 2)
assert(d == "after", "post-cancel recv got: " + str(d))
socket.tcpClose(conn)

<: "PASS cancel of recv-parked coroutine"
