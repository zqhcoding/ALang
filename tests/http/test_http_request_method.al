# http.request sends any HTTP method. The method name reaches the request
# line verbatim, headers and text/bytes bodies pass through, and invalid
# method tokens are rejected before anything is sent.
#
# A raw loopback server records the request line, headers and body so the
# client contract is asserted directly; libhv's routing only answers the
# standard verbs, which is exactly the gap this function fills.
import http
import socket
import time

PORT = 19231
LISTENER = socket.tcpListen("127.0.0.1", PORT, manual = true)
RUNNING = [true]

function FindHeaderEnd(buf) {
    i = 0
    while i + 3 < buf.len {
        if buf[i] == 13 && buf[i + 1] == 10 && buf[i + 2] == 13 && buf[i + 3] == 10 {
            return i
        }
        i += 1
    }
    return -1
}

function ReadRequest(conn) {
    buf = "".bytes()
    end = -1
    while end < 0 {
        end = FindHeaderEnd(buf)
        if end >= 0 {
            break
        }
        chunk = socket.tcpRecvBytes(conn, 65536, 5)
        if chunk.len == 0 {
            return void
        }
        buf = buf + chunk
    }
    head = buf[0:end].decode()
    body = buf[end + 4:buf.len]
    lines = head.split("\r\n")
    parts = lines[0].split(" ")
    headers = {}
    for i : range(1, lines.len) {
        colon = lines[i].find(":")
        if colon > 0 {
            headers[lines[i][0:colon].trim().lower()] = lines[i][colon + 1:].trim()
        }
    }
    length = headers.contains("content-length") ? int(headers["content-length"]) : 0
    while body.len < length {
        chunk = socket.tcpRecvBytes(conn, 65536, 5)
        if chunk.len == 0 {
            break
        }
        body = body + chunk
    }
    return {"method": parts[0], "body": body, "headers": headers}
}

function Respond(conn, text) {
    payload = text.bytes()
    head = "HTTP/1.1 200 OK\r\nContent-Length: " + str(payload.len) + "\r\nConnection: close\r\n\r\n"
    socket.tcpSend(conn, head.bytes())
    if payload.len > 0 {
        socket.tcpSend(conn, payload)
    }
}

function Serve() {
    while RUNNING[0] {
        conn = void
        try {
            conn = socket.tcpAccept(LISTENER, 0.1)
        } catch e {
            continue
        }
        if conn == void {
            continue
        }
        req = ReadRequest(conn)
        if req != void {
            seen = req["method"] + "|" + req["headers"].get("x-test", "") + "|" + req["body"].decode()
            Respond(conn, seen)
        }
        socket.tcpClose(conn)
    }
}

co { Serve() }

URL = "http://127.0.0.1:" + str(PORT) + "/"

# 1. A WebDAV method no fixed verb can send, with no body at all.
function Propfind() { return http.request("PROPFIND", URL) }
r1 = co Propfind()
<: r1.result.body
assert(r1.result.body == "PROPFIND||", "PROPFIND without body: " + r1.result.body)

# 2. The method name is case-insensitive and reaches the server in canonical
#    uppercase form; text body and headers pass through.
function Mkcol() { return http.request("mkcol", URL, "dir", {"X-Test": "yes"}) }
r2 = co Mkcol()
<: r2.result.body
assert(r2.result.body == "MKCOL|yes|dir", "mkcol with body: " + r2.result.body)

# 3. An empty string body is sent as a zero-length body.
function EmptyBody() { return http.request("PUT", URL, "", {"X-Test": "e"}) }
r3 = co EmptyBody()
<: r3.result.body
assert(r3.result.body == "PUT|e|", "empty body: " + r3.result.body)

# 4. A bytes body is sent as raw bytes; headers come as keyword arguments.
function BytesBody() { return http.request("PATCH", URL, b"ABC", headers={"X-Test": "b"}) }
r4 = co BytesBody()
<: r4.result.body
assert(r4.result.body == "PATCH|b|ABC", "bytes body: " + r4.result.body)

# 5. A void body slot (keyword form) leaves the request body-less and still
#    delivers headers and timeouts.
function VoidBody() { return http.request("DELETE", URL, body=void, headers={"X-Test": "v"}, timeout=5) }
r5 = co VoidBody()
<: r5.result.body
assert(r5.result.body == "DELETE|v|", "void body: " + r5.result.body)

# 6. Transport failures keep the typed exception contract.
function Refused() {
    try {
        return http.request("PROPFIND", "http://127.0.0.1:1/", timeout=2, connectTimeout=2)
    } catch e : ConnectionRefusedError {
        return "refused"
    } catch e : OSError {
        return "oserror"
    } catch e {
        return "wrong:" + type(e).name
    }
}
r6 = co Refused()
assert(r6.result == "refused" || r6.result == "oserror", "refused request: " + r6.result)

# 7. Argument validation: non-str method, missing method/url, empty or
#    separator-carrying method tokens, and the request-line injection shape.
function Expect(thunk) {
    try {
        thunk()
        return "no_error"
    } catch e : TypeError {
        return "type"
    } catch e : ValueError {
        return "value"
    } catch e {
        return "wrong:" + type(e).name
    }
}

a1 = co Expect(function() { return http.request(42, URL) })
assert(a1.result == "type", "non-str method: " + a1.result)

a2 = co Expect(function() { return http.request("GET") })
assert(a2.result == "type", "missing url: " + a2.result)

a3 = co Expect(function() { return http.request("", URL) })
assert(a3.result == "value", "empty method: " + a3.result)

a4 = co Expect(function() { return http.request("BAD METHOD", URL) })
assert(a4.result == "value", "method with a space: " + a4.result)

a5 = co Expect(function() { return http.request("GET\r\nX-Inject: 1", URL) })
assert(a5.result == "value", "method with CRLF: " + a5.result)

a6 = co Expect(function() { return http.request("FOOBAR", URL) })
assert(a6.result == "value", "method outside the transport table: " + a6.result)

RUNNING[0] = false
socket.udpClose(LISTENER)

print("test_http_request_method: PASS")
