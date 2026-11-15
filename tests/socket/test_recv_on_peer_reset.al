# Test tcpRecvBytes on a connection whose peer reset mid-handshake - crash repro
#
# BUG: serving a connection whose peer sent a request and closed within
# microseconds (reset arriving around the server's read) crashes the whole
# VM with a malloc abort instead of surfacing an error or EOF.
#
# Observed (deployed al, non-ASan build, macOS arm64):
#   [CRASH] why: SIGABRT
#   malloc: BUG_IN_CLIENT_OF_LIBMALLOC_POINTER_BEING_FREED_WAS_NOT_ALLOCATED
#   backtrace: VM::InstCallMethod <- VM::RunCoroSlice <- MnWorkerLoop
#   vm frame at crash: fn=<listener-serving function> pc=11, i.e. the
#   socket.tcpRecvBytes call on the freshly accepted connection.
#
# Expected: the read returns EOF (void/empty) or raises a socket error
# (ConnectionError / ConnectionResetError / BrokenPipeError); the process
# must never abort. The serving loop must keep running.
#
# Structure: a manual listener serves 80 connections; each client connects,
# sends a small request and closes immediately (no read, no hold). Many
# iterations raise the odds that the server's read lands exactly on the
# reset window. Crash reproduces roughly 1 in 10 runs of the aui-shaped
# 8-client storm; 80 rounds here make it near-certain.
import socket
import time

PORT = 19990

served = {"n": 0, "err": ""}
srv = socket.tcpListen("127.0.0.1", PORT, manual=true)

function Server() {
    n = 0
    deadline = time.monotonicMs() + 20000
    while n < 80 && time.monotonicMs() < deadline {
        conn = void
        try {
            conn = socket.tcpAccept(srv, 10)
        } catch e {
            name = type(e).name
            if name == "TimeoutError" {
                # a client connection lost in the kernel under the rapid
                # close storm: keep accepting until the deadline
                continue
            }
            served["err"] = "accept: " + name
            break
        }
        try {
            chunk = socket.tcpRecvBytes(conn, 4096, 2)
            if chunk != void && chunk.len > 0 {
                socket.tcpSend(conn, "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok")
            }
        } catch e {
            # the isolation family: reset / dead write / closed handle --
            # record and keep serving
            served["err"] = "serve: " + type(e).name
        }
        try {
            socket.tcpClose(conn)
        } catch ce {
        }
        served["n"] += 1
        n += 1
    }
    return void
}

co Server()

i = 0
while i < 80 {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpSend(c, "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n")
    socket.tcpClose(c)
    i += 1
}

# Give the server coroutine time to chew through the queue.
deadline = time.monotonicMs() + 20000
while served["n"] < 80 && time.monotonicMs() < deadline {
    time.sleep(0.1)
}

print("served=" + str(served["n"]) + "/80 lastErr=" + served["err"])
if served["n"] < 79 {
    print("FAIL: server stopped early (crash or error storm)")
    exit(1)
}
print("PASS: served without abort")
