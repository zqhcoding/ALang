#!al
# Guard: TLS certificate verification is ON by default for every https://
# request, with explicit opt-out (verify=false) and private-CA trust
# (caBundle) as the only bypasses (SPEC 12.3.2 http: TLS contract).
#
# Spawns a localhost HTTPS server holding a committed self-signed
# certificate (CN=localhost, helper: test_tls_server_child.al) and asserts:
#   1. default client: the self-signed server certificate is REJECTED with
#      VerifyError (MRO parent ConnectionError/OSError, .peerHost/.peerPort)
#   2. caBundle pointing at the same self-signed cert: TLS handshake and the
#      HTTP exchange succeed
#   3. verify=false: the exchange succeeds (explicit opt-out works)

import fs
import http
import os
import path
import sys
import time

binName = "al"
if sys.platform == "windows" {
  binName = "al.exe"
}
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin", binName)
assert(fs.isFile(exe), "interpreter not found at " + exe)
serverScript = path.join(path.dirName(sys.argv[0]), "test_tls_server_child.al")
certFile = path.join(path.dirName(sys.argv[0]), "tls_test_cert.pem")

# Start the helper server in the background; it stops itself after ~10s.
# POSIX shell: redirect and background in one popen. Windows: os.popen keeps
# the pipe open for as long as the child holds it, so a backgrounded server
# there must detach through cmd's start instead (os.system waits only for the
# intermediate cmd, and /b avoids a new console window).
if sys.platform == "windows" {
  os.system("start /b \"\" " + exe + " " + serverScript)
} else {
  os.popen(exe + " " + serverScript + " >/dev/null 2>&1 &", "r")
}

# Wait for the TLS listener: a VerifyError (or any non-refused failure)
# proves the port is bound and the TLS layer is up; refusal means retry.
ready = false
for i : range(25) {
  try {
    http.get("https://localhost:18443/", 500)
  } catch e : VerifyError {
    ready = true
    break
  } catch e : ConnectionRefusedError {
    time.sleep(0.2)
  } catch e {
    ready = true
    break
  }
}
assert(ready, "TLS helper server did not come up within the startup window")

# -- 1. default: self-signed certificate must be rejected ---------------------
r1 = ""
try {
  resp = http.get("https://localhost:18443/", 3000)
  r1 = %"no-rejection status={resp.status}"
} catch e : VerifyError {
  r1 = %"verify-error peer={e.peerHost}:{e.peerPort}"
} catch e {
  r1 = "wrong:" + type(e).name
}
assert(r1.find("verify-error") == 0, %"default client must reject a self-signed server, got {r1}")

# -- 2. caBundle: private-CA trust must complete the exchange ------------------
r2 = ""
try {
  resp2 = http.get("https://localhost:18443/", 3000, caBundle=certFile)
  r2 = %"status={resp2.status} body={resp2.body}"
} catch e {
  r2 = "wrong:" + type(e).name + ":" + e.message[0:40]
}
assert(r2 == "status=200 body=tls-ok", %"caBundle trust must complete the exchange, got {r2}")

# -- 3. verify=false: explicit opt-out -----------------------------------------
r3 = ""
try {
  resp3 = http.get("https://localhost:18443/", 3000, verify=false)
  r3 = %"status={resp3.status}"
} catch e {
  r3 = "wrong:" + type(e).name
}
assert(r3 == "status=200", %"explicit verify=false opt-out must work, got {r3}")

<: "PASS: https TLS verification contract"
