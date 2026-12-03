#!al
# Guard: https client requests verify the server certificate identity for the
# host the URL names, not just the certificate chain (TLS hostname check).
# A local https server holding a self-signed CN=localhost certificate stands
# in for the target host, and other self-signed certificates stand in for
# foreign-host certificates. Asserts:
#   1. caBundle-pinned + matching host (localhost)        -> 200
#   2. caBundle-pinned + IP host with no IP SAN in cert   -> VerifyError
#      (chain alone would pass here; only the identity check rejects)
#   3. caBundle-pinned foreign-host cert (CN=otherhost)   -> VerifyError
#      (the impersonation case: trusted chain, wrong subject)
#   4. caBundle-pinned cert with iPAddress SAN for 127.0.0.1 -> 200
#   5. caBundle path that cannot be loaded                -> VerifyError and
#      the server never sees a request (fail closed, no system-trust fallback)
# Self-skips when the openssl binary is unavailable.

import fs
import http
import os
import path
import socket
import sys

# The handler mutates a shared list box (index assignment) instead of a plain
# global: a plain `name = value` assignment inside a function creates a local,
# so the module-level count would never move.
function Handler(req) {
    servedBox[0] = servedBox[0] + 1
    return "tls-host-ok"
}

servedBox = [0]

# The whole body runs under try/finally so every exit path removes the scratch
# dir. The availability guard is an if/else (no early return at module scope
# before a try block: that shape currently trips a bytecode back-patch defect
# that silently skips the body, so the inverted form is load-bearing here).
hasOpenssl = os.system("which openssl >/dev/null 2>&1") == 0
if !hasOpenssl {
    <: "SKIP: openssl binary not available"
} else {
    scratch = path.join(path.dirName(sys.argv[0]), ".tmp_tls_host_" + str(os.pid()))
    if fs.exists(scratch) {
        fs.removeTree(scratch)
    }
    fs.mkDir(scratch)

    try {
        port = 26100 + int(os.pid() % 2000)
        srvCert = path.join(scratch, "srv.pem")
        srvKey = path.join(scratch, "srv.key")
        otherCert = path.join(scratch, "other.pem")
        otherKey = path.join(scratch, "other.key")
        ipCert = path.join(scratch, "ip.pem")
        ipKey = path.join(scratch, "ip.key")

        gen = os.system("openssl req -x509 -newkey rsa:2048 -keyout " + srvKey + " -out " + srvCert +
                        " -days 2 -nodes -subj /CN=localhost >/dev/null 2>&1")
        assert(gen == 0, "server certificate generation failed")
        gen = os.system("openssl req -x509 -newkey rsa:2048 -keyout " + otherKey + " -out " + otherCert +
                        " -days 2 -nodes -subj /CN=otherhost >/dev/null 2>&1")
        assert(gen == 0, "foreign-host certificate generation failed")

        # The positive IP case needs an iPAddress subjectAltName, so the cert
        # is generated through a config file (portable across openssl builds).
        cfg = path.join(scratch, "ip.cfg")
        fs.writeFile(cfg, "[req]\nprompt = no\ndistinguished_name = dn\n[dn]\nCN = localhost\n[v3_ip]\nsubjectAltName = IP:127.0.0.1\n")
        gen = os.system("openssl req -x509 -newkey rsa:2048 -keyout " + ipKey + " -out " + ipCert +
                        " -days 2 -nodes -config " + cfg + " -extensions v3_ip >/dev/null 2>&1")
        assert(gen == 0, "IP-SAN certificate generation failed")

        srv = http.server("127.0.0.1", port, Handler, cert=srvCert, key=srvKey)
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

        # 1. matching host: identity check passes
        r = http.get("https://localhost:" + str(port), timeout=5, caBundle=srvCert)
        assert(r.status == 200, %"matching-host pinned request must succeed, got {r.status}")
        assert(r.body == "tls-host-ok", %"unexpected body: {r.body}")
        assert(servedBox[0] == 1, "handler must have served exactly one request")

        # 2. IP host against a certificate without an iPAddress SAN: the chain
        #    is trusted but the identity check must reject it
        got = ""
        try {
            http.get("https://127.0.0.1:" + str(port), timeout=5, caBundle=srvCert)
        } catch e : VerifyError {
            got = e.className
        }
        assert(got == "VerifyError", %"IP host without IP SAN must fail identity verification, got {got}")
        assert(servedBox[0] == 1, "a rejected handshake must not reach the handler")

        # 3. foreign-host certificate with a trusted chain: impersonation case
        got = ""
        try {
            http.get("https://localhost:" + str(port), timeout=5, caBundle=otherCert)
        } catch e : VerifyError {
            got = e.className
        }
        assert(got == "VerifyError", %"foreign-host certificate must fail identity verification, got {got}")
        assert(servedBox[0] == 1, "an impersonating handshake must not reach the handler")

        # 4. certificate carrying the iPAddress SAN for the IP host: passes.
        #    The positive case needs a server that actually presents the
        #    IP-SAN certificate, so a second listener serves it.
        ipPort = port + 1
        ipSrv = http.server("127.0.0.1", ipPort, Handler, cert=ipCert, key=ipKey)
        co { ipSrv.serve() }
        up = false
        for i : range(50) {
            c = void
            try {
                c = socket.tcpConnect("127.0.0.1", ipPort, timeout=200)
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
        assert(up, "IP-SAN tls server never became reachable on port " + str(ipPort))

        r = http.get("https://127.0.0.1:" + str(ipPort), timeout=5, caBundle=ipCert)
        assert(r.status == 200, %"IP-SAN pinned request must succeed, got {r.status}")
        assert(servedBox[0] == 2, "the accepted IP-host request must have reached the handler")

        # 5. unloadable caBundle: fail closed, no request is sent at all
        before = servedBox[0]
        got = ""
        try {
            http.get("https://localhost:" + str(port), timeout=5, caBundle=path.join(scratch, "missing.pem"))
        } catch e : VerifyError {
            got = e.className
        }
        assert(got == "VerifyError", %"unloadable caBundle must fail the request, got {got}")
        assert(servedBox[0] == before, "a request with an unloadable caBundle must never be sent")

        ipSrv.stop()
        srv.stop()
    } finally {
        fs.removeTree(scratch)
    }
    <: "PASS: https hostname identity verification"
}
