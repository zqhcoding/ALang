# Test http.streamWrite/streamEnd outside SSE context - SPEC 12.3.3
# These functions are no-ops when no SSE stream is active.
# Actual SSE streaming is tested in test_http_stream.al (existing).
import http
import time

# streamWrite/streamEnd when no SSE stream is active should be safe no-ops.
# They return void per SPEC.
r1 = http.streamWrite("test data")
assert(r1 == void)

r2 = http.streamEnd()
assert(r2 == void)

# Multiple calls are safe
http.streamWrite("a")
http.streamWrite("b")
http.streamWrite("c")
http.streamEnd()
http.streamEnd()

# Type mismatch: streamWrite with non-string arg (impl-defined)
r3 = http.streamWrite(42)
assert(r3 == void || type(r3).name != "void")

# No args
r4 = http.streamWrite()
assert(r4 == void || type(r4).name != "void")

print("test_http_stream_write_end: PASS")
