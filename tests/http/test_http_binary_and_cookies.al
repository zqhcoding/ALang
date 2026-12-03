#!al
# Guard: binary fidelity and header/query contracts of the http module.
#   1. staticFile serves a file containing NUL bytes whole: the client's
#      .bytes() carries every byte (a string conversion would cut at the
#      first NUL).
#   2. a handler returning a bytes body sends it byte-for-byte; the client
#      reads it back through .bytes().
#   3. a client Cookie header reaches the handler dict (libhv moves Cookie
#      headers into its cookie structs; the adapter reconstructs them).
#   4. Set-Cookie response headers reach the client dict (reconstructed from
#      the parsed cookie structs; with several Set-Cookie headers the dict
#      keeps the last one).
#   5. req["path"] carries the bare path; req["query"] carries the query
#      string, so exact-path route matching no longer 404s on queries.
import fs
import http
import os
import path
import socket
import sys
import time

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_http_binary_" + str(os.pid()))
if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)

pngBytes = b"PNGDATA\x00\x89\x50\x4e\x47\x00MORE"
pngFile = path.join(scratch, "img.png")
fs.writeBytes(pngFile, pngBytes)
assert(fs.readBytes(pngFile).len == pngBytes.len, "fixture file round-trip mismatch")

function Handler(req) {
    if req["path"] == "/img.png" {
        return http.staticFile(req, scratch)
    }
    if req["path"] == "/echo-bytes" {
        return {"status": 200, "body": b"bin\x00ary\x00tail", "contentType": "application/octet-stream"}
    }
    if req["path"] == "/info" {
        return "path=[" + req["path"] + "] query=[" + str(req["query"]) + "]"
    }
    if req["path"] == "/cookie" {
        cookie = "missing"
        try {
            cookie = req["headers"]["Cookie"]
        } catch e {
            cookie = "missing"
        }
        return "cookie=[" + cookie + "]"
    }
    return "other"
}

port = 18520 + int(os.pid() % 200)
srv = http.server("127.0.0.1", port, Handler)
co { srv.serve() }
time.sleep(0.3)

base = "http://127.0.0.1:" + str(port)

# 1. staticFile: binary file served whole
r = http.get(base + "/img.png")
assert(r.status == 200, %"staticFile must serve 200, got {r.status}")
raw = r.bytes()
assert(raw.len == pngBytes.len, %"staticFile bytes must be whole, got {raw.len} want {pngBytes.len}")
assert(str(raw) == str(pngBytes), "staticFile content must match the file bytes")

# 2. handler bytes body round-trip
r2 = http.get(base + "/echo-bytes")
assert(r2.status == 200, %"bytes body handler must serve 200, got {r2.status}")
raw2 = r2.bytes()
assert(raw2.len == 12, %"bytes body must arrive whole, got {raw2.len}")
assert(str(raw2) == "bin\x00ary\x00tail", "bytes body content must match")

# 3. request Cookie header reaches the handler dict
r3 = http.post(base + "/cookie", "", headers={"Cookie": "sess=abc; theme=dark"})
assert(r3.body.find("cookie=[sess=abc; theme=dark]") >= 0, %"Cookie header must reach the handler, got {r3.body}")

# 4. Set-Cookie response headers reach the client dict
rawPort = port + 1
function RawServer() {
    l = socket.tcpListen("127.0.0.1", rawPort, manual=true)
    conn = socket.tcpAccept(l, 5)
    head = ""
    for i : range(20) {
        chunk = socket.tcpRecv(conn, 1024)
        if chunk != void {
            head += chunk
        }
        if head.find("\r\n\r\n") >= 0 {
            break
        }
    }
    resp = "HTTP/1.1 200 OK\r\nSet-Cookie: a=1\r\nSet-Cookie: b=2\r\nContent-Type: text/plain\r\nContent-Length: 2\r\nConnection: close\r\n\r\nok"
    socket.tcpSend(conn, resp)
    socket.tcpClose(conn)
    socket.tcpClose(l)
    return "served"
}
rawCo = co RawServer()
time.sleep(0.2)
r4 = http.get("http://127.0.0.1:" + str(rawPort) + "/")
assert(rawCo.result == "served", "raw responder coroutine must complete")
assert(r4.status == 200, %"raw responder must serve 200, got {r4.status}")
gotSetCookie = ""
try {
    gotSetCookie = r4.headers["Set-Cookie"]
} catch e {
    gotSetCookie = "missing"
}
assert(gotSetCookie == "b=2", %"Set-Cookie must reach the client dict (last of the two wins), got {gotSetCookie}")

# 5. path/query split in the request dict
r5 = http.get(base + "/info?a=1&b=2")
assert(r5.body == "path=[/info] query=[a=1&b=2]", %"path/query split mismatch, got {r5.body}")

srv.stop()
fs.removeTree(scratch)
print("PASS http binary and cookies")
