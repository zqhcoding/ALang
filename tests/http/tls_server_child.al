import http
import path
import sys
import time

# Helper child process for test_tls_verify.al: a self-terminating HTTPS
# server on a fixed port, holding the committed self-signed certificate
# (CN=localhost, 10-year validity). The parent test probes it with the
# default verify-on client, an explicit caBundle trust, and an explicit
# verify=false opt-out; this server then stops itself.

here = path.dirName(sys.argv[0])
certFile = path.join(here, "tls_test_cert.pem")
keyFile = path.join(here, "tls_test_key.pem")

s = http.server("127.0.0.1", 18443, function(req) {
  return "tls-ok"
}, cert=certFile, key=keyFile)

function Stopper() {
  time.sleep(10)
  s.stop()
}

co Stopper()
s.serve()
<: "TLS-SERVER-EXIT"
