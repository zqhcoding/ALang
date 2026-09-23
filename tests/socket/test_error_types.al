#!al
# Positive pins for socket/http typed error families (SPEC 27 OSError family
# rows: ConnectionRefusedError / DnsError are documented exception classes and
# must surface on network failures). Uses closed/invalid ports and an
# RFC 6761 .invalid host so the probes are network-independent.

import socket
import http

# -- socket.tcpConnect: connection refused (port 1 is reserved/unused) --------
r = ""
try {
  socket.tcpConnect("127.0.0.1", 1, 500)
} catch e : ConnectionRefusedError {
  r = "refused"
} catch e {
  r = "wrong:" + type(e).name
}
assert(r == "refused", %"tcpConnect refused must raise ConnectionRefusedError, got {r}")

# -- socket.tcpConnect: DNS failure ---------------------------------------------
r = ""
try {
  socket.tcpConnect("probe-nonexistent.invalid", 80, 1000)
} catch e : DnsError {
  r = "dns"
} catch e {
  r = "wrong:" + type(e).name
}
assert(r == "dns", %"tcpConnect DNS failure must raise DnsError, got {r}")

# -- http.get: connection refused ------------------------------------------------
r = ""
try {
  http.get("http://127.0.0.1:1/", 500)
} catch e : ConnectionRefusedError {
  r = "refused"
} catch e {
  r = "wrong:" + type(e).name
}
assert(r == "refused", %"http.get refused must raise ConnectionRefusedError, got {r}")

# -- http.get: DNS failure --------------------------------------------------------
r = ""
try {
  http.get("http://probe-nonexistent.invalid/", 1000)
} catch e : DnsError {
  r = "dns"
} catch e {
  r = "wrong:" + type(e).name
}
assert(r == "dns", %"http.get DNS failure must raise DnsError, got {r}")

# -- socket.udpBind: unbindable address -------------------------------------------
r = ""
try {
  socket.udpBind("1.2.3.4", 80)
} catch e : OSError {
  r = "os-error"
} catch e {
  r = "wrong:" + type(e).name
}
assert(r == "os-error", %"udpBind on unbindable address must raise OSError, got {r}")

<: "PASS: socket/http error types"
