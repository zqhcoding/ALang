#!al
# Guard: http edge contracts through the raw wire. A handler sees the
# client's Range header and its 206 dict response passes through the client
# untouched; the client auto-follows a 302 redirect to the local target and
# surfaces the final response; a chunked response body decodes transparently
# into the full payload; a malformed request line gets no valid reply but
# leaves the server alive for the next request; and a multi-hundred-KB body
# round-trips byte-identical through the echo handler.
import http
import socket
import time
import os

failures = ""
base = 19790 + int(os.pid() % 40)

function EdgeHandler(req) {
    if req["path"] == "/range" {
        return {"status": 206, "body": "PARTIAL", "contentType": "text/plain"}
    }
    if req["path"] == "/echo" {
        return {"status": 200, "body": req["body"], "contentType": "application/octet-stream"}
    }
    return {"status": 200, "body": "fine"}
}
srv = http.server("127.0.0.1", base, EdgeHandler)
co { srv.serve() }
time.sleep(0.3)

# Arm 1: the Range header reaches the handler; the 206 passes through.
resp = http.request("GET", "http://127.0.0.1:" + str(base) + "/range", "", {"Range": "bytes=5-9"})
if resp.status != 206 || resp.body != "PARTIAL" {
    failures += "the Range request must reach the handler and keep the 206; got status " + str(resp.status) + "; "
}

# Arm 2: a 302 redirect to the local target auto-follows.
raw = socket.tcpListen("127.0.0.1", base + 1, true)
function Raw302(l) {
    conn = socket.tcpAccept(l, 10)
    hdr = ""
    while !hdr.contains("\r\n\r\n") {
        hdr += socket.tcpRecv(conn, 5)
    }
    reply = "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:" + str(base) + "/\r\nContent-Length: 0\r\n\r\n"
    socket.tcpSend(conn, reply)
    socket.tcpClose(conn)
    return 1
}
rawCo = co Raw302(raw)
time.sleep(0.2)
followed = false
try {
    resp2 = http.get("http://127.0.0.1:" + str(base + 1) + "/")
    if resp2.status == 200 && resp2.body == "fine" {
        followed = true
    }
} catch e {
    failures += "the 302 follow threw: " + str(e) + "; "
}
if !followed {
    failures += "a 302 with a local Location must auto-follow to the final 200; "
}
rawCo.wait(10000)
socket.udpClose(raw)

# Arm 3: a chunked response body decodes transparently.
raw2 = socket.tcpListen("127.0.0.1", base + 2, true)
function RawChunked(l) {
    conn = socket.tcpAccept(l, 10)
    hdr = ""
    while !hdr.contains("\r\n\r\n") {
        hdr += socket.tcpRecv(conn, 5)
    }
    payload = "hello chunked world"
    head = payload.slice(0, 6)
    tail = payload.slice(6)
    reply = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"
    # chunk sizes are hex: 6 and 13 bytes
    reply += "6\r\n" + head + "\r\n"
    reply += "d\r\n" + tail + "\r\n"
    reply += "0\r\n\r\n"
    socket.tcpSend(conn, reply)
    socket.tcpClose(conn)
    return 1
}
chunkCo = co RawChunked(raw2)
time.sleep(0.2)
decoded = false
try {
    resp3 = http.get("http://127.0.0.1:" + str(base + 2) + "/")
    if resp3.status == 200 && resp3.body == "hello chunked world" {
        decoded = true
    }
} catch e {
    failures += "the chunked response threw: " + str(e) + "; "
}
if !decoded {
    failures += "a chunked response body must decode to the full payload; "
}
chunkCo.wait(10000)
socket.udpClose(raw2)

# Arm 4: a malformed request line gets no valid reply; the server survives.
w = socket.tcpConnect("127.0.0.1", base, 2)
socket.tcpSend(w, "GARBAGE GARBAGE\r\n\r\n")
out = ""
deadline = time.timeMs() + 2000
while time.timeMs() < deadline {
    c = socket.tcpRecv(w, 0.5)
    if c.len == 0 {
        break
    }
    out += c
}
socket.tcpClose(w)
if out.contains("HTTP/1.1 500") {
    failures += "a malformed request must not surface as a handler fault; "
}
resp4 = http.get("http://127.0.0.1:" + str(base) + "/")
if resp4.status != 200 {
    failures += "the server must keep serving after a malformed request; got " + str(resp4.status) + "; "
}

# Arm 5: a multi-hundred-KB body round-trips byte-identical.
big = "ab".repeat(200000)
resp5 = http.post("http://127.0.0.1:" + str(base) + "/echo", big)
if resp5.status != 200 || resp5.body != big {
    failures += "the large body round-trip broke; got len " + str(resp5.body.len) + "; "
}

srv.stop()
time.sleep(0.2)

assert(failures == "", failures)
<: "test_http_raw_wire_edges: PASS"
