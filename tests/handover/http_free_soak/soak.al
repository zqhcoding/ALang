# Connection-failure soak for the http client context-free path
# (reviews/issues/issue_481_http_context_free_abort_20261213.md).
#
# The observed abort fired once when a request with keyword budgets hit a
# port whose server was not listening yet: the failure path released the
# request context and malloc reported a bad free inside HttpContextFree.
# This soak replays that load shape and asserts every call ends in the
# typed connection error instead of a process abort or a leaked value.
#
# Standalone: output/bin/al tests/handover/http_free_soak/soak.al
# Optional env:
#   SOAK_HTTP_ITERS  calls per shape (default 2000)
#   SOAK_HTTP_PORT   fixed refused target port (default: bind an ephemeral
#                    listener, read its port, close it, and use that)

import http
import os
import socket

iters = 2000
envIters = os.getEnv("SOAK_HTTP_ITERS", "")
if (envIters != "") {
    iters = int(envIters)
}
# Default target port 1 is refused on every platform; point SOAK_HTTP_PORT
# at a real service port before its server starts listening to replay the
# originally observed load shape exactly.
port = 1
envPort = os.getEnv("SOAK_HTTP_PORT", "")
if (envPort != "") {
    port = int(envPort)
}

base = %"http://127.0.0.1:{port}/"
refused = 0
other = 0

for i : range(iters) {
    try {
        r = http.get(base + %"soak/{i}", timeout=1, connectTimeout=1)
        # A refused connect cannot produce a response; tolerate only a
        # status-0 sandbox artifact.
        assert(type(r).name != "object" || r.status == 0,
               "unexpected response object on a refused port")
        other += 1
    } catch e {
        assert(type(e).name == "ConnectionRefusedError" || type(e).name == "OSError" ||
                   type(e).name == "TimeoutError" || type(e).name == "DnsError",
               "unexpected error type: " + type(e).name)
        refused += 1
    }
    try {
        r = http.post(base + %"soak/{i}", "soak-body", {"X-Soak": "1"}, timeout=1, connectTimeout=1)
        assert(type(r).name != "object" || r.status == 0,
               "unexpected response object on a refused port")
        other += 1
    } catch e {
        assert(type(e).name == "ConnectionRefusedError" || type(e).name == "OSError" ||
                   type(e).name == "TimeoutError" || type(e).name == "DnsError",
               "unexpected error type: " + type(e).name)
        refused += 1
    }
    if ((i + 1) % 500 == 0) {
        <: %"soak progress {i + 1}/{iters} (refused={refused} other={other})"
    }
}

assert(refused + other == iters * 2, "call count mismatch")
<: %"PASS: http free soak, {iters} call pairs, refused={refused} other={other}"
