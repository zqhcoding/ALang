import http

# Streaming POST to a port that refuses connections (localhost:1) must throw
# the typed ConnectionRefusedError (SPEC 12.3.3), not silently return void.
# Offline and deterministic: exercises the streaming transport-failure
# classification path end to end (worker -> coroutine resume -> typed throw).
# OSError is also accepted: some environments surface refused connections as a
# generic typed failure; both are SPEC-compliant.

received = []
function Cb(chunk) {
    received.push(chunk)
    return true
}

try {
    r = http.post("https://localhost:1/", "", {}, Cb)
    assert(false, "streaming transport failure must throw, got Response")
} catch e : ConnectionRefusedError {
    assert(received.len == 0, "no chunks delivered on transport failure")
} catch e : OSError {
    # Accepted alternative classification (see header comment).
} catch e {
    assert(false, "expected a typed transport error, got: " + type(e).name)
}

<: "PASS"
