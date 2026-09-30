# Stress: socket close on a worker thread racing the event loop's in-flight
# timer/watcher callbacks for the same connection.
#
# Per round a coroutine runs tcpRecv with a 1ms timeout (arming the recv
# timeout timer + read watcher) and, on the timeout error path, immediately
# tcpClose's the connection - on the M:N runtime both run on a WORKER thread
# while the main thread's event loop may be mid-dispatch of that very
# timeout callback (OnSocketTimeout) or a stale read event. Before the
# event-loop synchronization contract (DelTimer/UnwatchFd waiting out
# in-flight callbacks, watchers vector locking) this raced the callback
# against the freed SocketContext and tore the unguarded watchers vector.
#
# Expected: completes with the PASS marker; no crash / ASan report.

import socket

host = "127.0.0.1"
port = 18471

listener = socket.tcpListen(host, port)
assert(listener != void, "tcpListen failed")

stats = {"rounds": 0, "timeouts": 0, "closes": 0}

function Racer(idx) {
    extern stats
    for r : range(24) {
        conn = void
        try {
            conn = socket.tcpConnect(host, port, 0.5)
            if conn == void {
                continue
            }
            socket.tcpSend(conn, "race-" + str(idx))
            # 1ms timeout: the timer callback and the close below race on
            # the event loop vs this worker thread every round.
            data = socket.tcpRecv(conn, 0.001)
            if data != void {
                stats["rounds"] = stats["rounds"] + 1
            }
        } catch e {
            # TimeoutError is the expected shape (nothing echoes back).
            stats["timeouts"] = stats["timeouts"] + 1
        }
        if conn != void {
            socket.tcpClose(conn)
            stats["closes"] = stats["closes"] + 1
        }
    }
}

racers = []
for i : range(8) {
    racers.append(co Racer(i))
}
for c : racers {
    c.result
}

assert(stats["closes"] > 0, "no closes completed: " + str(stats))
<: "PASS socket close-vs-dispatch race stress " + str(stats)
