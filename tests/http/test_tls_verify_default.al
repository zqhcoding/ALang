#!al
# Guard: https certificate verification is ON by default.
#
# A local openssl s_server with a self-signed certificate stands in for a
# self-signed/MITM host:
#   1. default request        -> VerifyError (typed; subclass of
#                                ConnectionError per the sec.27 MRO)
#   2. caBundle=<server cert> -> success (explicit trust pinning)
#   3. verify=false           -> success (explicit opt-out)
#
# Self-skips when the openssl binary is unavailable.

import fs
import http
import os
import path
import socket
import sys

if os.system("which openssl >/dev/null 2>&1") != 0 {
    <: "SKIP: openssl binary not available"
} else {

    scratch = path.join(path.dirName(sys.argv[0]), ".tmp_tls_" + str(os.pid()))
    if fs.exists(scratch) {
        fs.removeTree(scratch)
    }
    fs.mkDir(scratch)

    port = 24100 + int(os.pid() % 2000)
    cert = path.join(scratch, "cert.pem")
    key = path.join(scratch, "key.pem")

    # -- self-signed certificate for localhost --------------------------------
    gen = os.system("openssl req -x509 -newkey rsa:2048 -keyout " + key + " -out " + cert +
                    " -days 2 -nodes -subj /CN=localhost >/dev/null 2>&1")
    assert(gen == 0, "self-signed certificate generation failed")

    serverProc = 0
    serverUp = false
    try {
        # -- start s_server (backgrounded; capture the shell-reported pid) ------
        out = os.popen("sh -c 'openssl s_server -www -accept " + str(port) + " -cert " + cert +
                       " -key " + key + " >/dev/null 2>&1 & echo $!'", "r")
        serverProc = int(out.trim())
        assert(serverProc > 0, "s_server did not report a pid")

        # -- wait for the listener (refused connection = not up yet) --------------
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
        assert(up, "s_server never became reachable on port " + str(port))

        # -- 1. default: verification must FAIL against the self-signed host -----
        got = ""
        try {
            r = http.get("https://localhost:" + str(port), timeout=5)
            assert(false, "default https request must not succeed against a self-signed certificate")
        } catch e : VerifyError {
            got = e.className
        }
        assert(got == "VerifyError",
               %"default verify must raise VerifyError, got {got}")

        # -- 2. caBundle: explicit trust pinning succeeds -------------------------
        r2 = http.get("https://localhost:" + str(port), timeout=5, caBundle=cert)
        assert(r2.status == 200, %"caBundle-pinned request must succeed, got status {r2.status}")

        # -- 3. verify=false: explicit opt-out succeeds ---------------------------
        r3 = http.get("https://localhost:" + str(port), timeout=5, verify=false)
        assert(r3.status == 200, %"verify=false request must succeed, got status {r3.status}")

        serverUp = true
    } finally {
        if serverProc > 0 {
            os.kill(serverProc, 15)
        }
        if fs.exists(scratch) {
            fs.removeTree(scratch)
        }
    }

    assert(serverUp, "tls scenarios did not complete")
    <: "PASS: https certificate verification defaults"
}
