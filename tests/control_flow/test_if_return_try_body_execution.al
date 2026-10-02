#!al
# Guard: a top-level early-return guard followed by a try/finally must keep
# executing the module body. The bytecode back-patch of the guard's false
# branch has been observed to target the guard body's return instruction
# instead of the instruction past it when a later try block participates in
# patch bookkeeping - the module then exits silently with rc=0 and the body
# never runs, turning rc-based guarded tests false-green. The statement
# sequence mirrors the server TLS guard's skeleton because the trigger is
# instruction-offset sensitive; unrelated length changes may silence it
# (green = body executes = correct), the bytecode-level evidence lives in
# the filed investigation record.
import fs
import http
import os
import path
import socket
import sys

if os.system("which openssl >/dev/null 2>&1") != 0 {
    <: "SKIP: openssl binary not available"
    return
}

function Handler(req) {
    return "tls-server-ok"
}

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_iftry_" + str(os.pid()))
if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)

# The scratch dir holds the generated key material for this run only: the
# whole body runs under try/finally so every exit path (assert abort, skipped
# shutdown, success) removes it instead of leaking stale srv_tls dirs here.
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
<: "BODY-EXECUTED"
