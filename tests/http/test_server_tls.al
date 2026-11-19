#!al
# Guard: http.server serves TLS when cert= + key= are provided (server-side
# server-side TLS). A local self-signed certificate stands in for a real one:
#   - https request with caBundle=<cert> -> 200
#   - https request with default verify  -> VerifyError (chain untrusted)
# The plain-http server contract is untouched (existing serve tests).
# Self-skips when the openssl binary is unavailable.

import fs
import http
import os
import path
import socket
import sys

function Handler(req) {
    return "tls-server-ok"
}

# The scratch dir holds the generated key material for this run only: the
# whole body runs under try/finally so every exit path (assert abort, skipped
# shutdown, success) removes it instead of leaking stale srv_tls dirs here.
# The availability guard is an if/else (no early return at module scope): an
# early-return guard followed by a try block currently trips a bytecode
# back-patch defect that silently skips the body (see the filed
# if-return-try investigation), so the inverted shape is load-bearing here.
hasOpenssl = os.system("which openssl >/dev/null 2>&1") == 0
if !hasOpenssl {
    <: "SKIP: openssl binary not available"
} else {
    scratch = path.join(path.dirName(sys.argv[0]), ".tmp_srv_tls_" + str(os.pid()))
    if fs.exists(scratch) {
        fs.removeTree(scratch)
    }
    fs.mkDir(scratch)

    try {
        port = 25300 + int(os.pid() % 2000)
        cert = path.join(scratch, "srv.pem")
        key = path.join(scratch, "srv.key")

        gen = os.system("openssl req -x509 -newkey rsa:2048 -keyout " + key + " -out " + cert +
                        " -days 2 -nodes -subj /CN=localhost >/dev/null 2>&1")
        assert(gen == 0, "self-signed certificate generation failed")

        srv = http.server("127.0.0.1", port, Handler, cert=cert, key=key)
        co { srv.serve() }

        # wait for the listener
        up = false
        for i : range(50) {
            c = void
            try {
                c = socket.tcpConnect("127.0.0.1", port, timeout=200)
            } catch e : ConnectionError {
                os.sleep(0.1)
                continue
            }
            if c != void {
                up = true
                socket.tcpClose(c)
                break
            }
        }
        assert(up, "tls server never became reachable on port " + str(port))

        # caBundle-pinned request succeeds
        r = http.get("https://localhost:" + str(port), timeout=5, caBundle=cert)
        assert(r.status == 200, %"caBundle-pinned https request must succeed, got {r.status}")
        assert(r.body == "tls-server-ok", %"unexpected body: {r.body}")

        # default verify fails against the self-signed chain
        got = ""
        try {
            http.get("https://localhost:" + str(port), timeout=5)
        } catch e : VerifyError {
            got = e.className
        }
        assert(got == "VerifyError", %"default verify must fail on the self-signed server, got {got}")

        srv.stop()
    } finally {
        fs.removeTree(scratch)
    }
    <: "PASS: http.server TLS"
}
